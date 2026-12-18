import { SQL } from "bun";
import { join } from "node:path";
import { createHash } from "node:crypto";

export function localDatabase(port: number, username: string, password: string) {
  if (!Number.isInteger(port) || port <= 0 || port > 65535 || !password) {
    throw new Error("Expected a local PostgreSQL port and password");
  }
  return new SQL({
    adapter: "postgres", hostname: "127.0.0.1", port,
    database: "postgres", username, password,
    connectionTimeout: 5, max: 6, tls: false,
  });
}

// The battle entry receives database connection settings through a private,
// short-lived stdin pipe. Keep the persistent and preflight roles fixed.
export async function readDatabaseInput(): Promise<{
  port: number; password: string; owner?: string; players?: [string, string];
}> {
  const chunks: Uint8Array[] = [];
  let size = 0;
  let bytes: Buffer | undefined;
  try {
    for await (const chunk of Bun.stdin.stream()) {
      chunks.push(chunk);
      size += chunk.length;
      if (size > 4096) throw new Error();
    }
    bytes = Buffer.concat(chunks, size);
    const { port, password, owner, players } = JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(bytes));
    if (!Number.isInteger(port) || port < 1 || port > 65535 ||
      typeof password !== "string" || !/^[a-f0-9]{64}$/.test(password) ||
      (owner !== undefined && (typeof owner !== "string" || !owner || owner.length > 256)) ||
      (players !== undefined && (!Array.isArray(players) || players.length !== 2 ||
        players.some(path => typeof path !== "string" || !path || path.length > 1024)))) throw new Error();
    return { port, password, owner, players };
  } catch {
    throw new Error("Expected local database connection settings on the startup pipe");
  } finally {
    bytes?.fill(0);
    for (const chunk of chunks) chunk.fill(0);
  }
}

const migrations = ["001-accounts.sql", "002-inventory.sql", "003-loadout-groups.sql"];

export async function migrate(db: SQL) {
  await db.begin(async tx => {
    await tx`SELECT pg_advisory_xact_lock(20121217)`;
    await tx`CREATE TABLE IF NOT EXISTS schema_versions (
        name text PRIMARY KEY, digest text NOT NULL, applied_at timestamptz NOT NULL DEFAULT now()
    )`;
    const installed = await tx<{ name: string; digest: string }[]>`
      SELECT name, digest FROM schema_versions ORDER BY name`;
    if (installed.length > migrations.length) throw new Error("Database is newer than the server");
    for (const [i, file] of migrations.entries()) {
      const path = join(import.meta.dir, "..", "migrations", file);
      const source = (await Bun.file(path).text()).replaceAll("\r\n", "\n");
      const digest = createHash("sha256").update(source).digest("hex");
      const previous = installed[i];
      if (previous) {
        if (previous.name !== file || previous.digest !== digest) {
          throw new Error(`Migration does not match the local database: ${file}`);
        }
        continue;
      }
      // SQL comes only from the versioned, fixed list of project files above.
      await tx.unsafe(source).simple();
      await tx`INSERT INTO schema_versions (name, digest) VALUES (${file}, ${digest})`;
    }
  });
}

// Run before starting HTTP. Only the bootstrap process gets the cluster owner's password.
if (import.meta.main) {
  const input = Bun.argv[2] === "--stdin" ? await readDatabaseInput() : undefined;
  const db = localDatabase(input?.port ?? Number(Bun.env.CSO_PG_PORT),
    "local_owner", input ? input.owner ?? "" : Bun.env.CSO_PG_OWNER ?? "");
  const runtime = input?.password ?? Bun.env.CSO_PG_PASSWORD;
  if (!runtime || !/^[a-f0-9]{64}$/.test(runtime)) throw new Error("Missing local role password");
  try {
    await migrate(db);
    await db.begin(async tx => {
      const [role] = await tx`SELECT 1 FROM pg_roles WHERE rolname = 'cso_runtime'`;
      if (!role) {
        // PostgreSQL does not accept bind parameters in CREATE ROLE. Quote in the server.
        const [statement] = await tx`SELECT format(
          'CREATE ROLE cso_runtime LOGIN PASSWORD %L', ${runtime}::text
        ) AS sql`;
        await tx.unsafe(statement.sql);
      }
      await tx`GRANT USAGE ON SCHEMA public TO cso_runtime`;
      await tx`GRANT SELECT, INSERT ON accounts, characters, operations, participants TO cso_runtime`;
      await tx`GRANT SELECT, INSERT, UPDATE ON wallets, matches, loadouts TO cso_runtime`;
      await tx`GRANT SELECT, INSERT, UPDATE, DELETE ON inventory TO cso_runtime`;
      await tx`GRANT USAGE ON ALL SEQUENCES IN SCHEMA public TO cso_runtime`;
    });
    console.log("Local database is ready.");
  } catch {
    console.error("Local database initialization failed. Existing data was preserved.");
    process.exitCode = 1;
  } finally {
    await db.close();
  }
}
