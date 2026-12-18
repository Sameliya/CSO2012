import type { SQL } from "bun";

export interface Registration {
  username: string;
  password: string;
}

export function isRegistration(body: unknown): body is Registration {
  if (typeof body !== "object" || body === null || Array.isArray(body)) return false;
  const { username, password } = body as Partial<Registration>;
  return Object.keys(body).length === 2
    && typeof username === "string" && /^[A-Za-z0-9_]{4,16}$/.test(username)
    && typeof password === "string" && /^[!-~]{8,32}$/.test(password);
}

export class Accounts {
  private dummy?: Promise<string>;
  constructor(private readonly db: SQL) {}

  // Only for accounts created by this installation. Never pass a character ID from the wire.
  async authenticate(input: Registration) {
    if (!isRegistration(input)) return null;
    const [row] = await this.db<{character_id: number; username: string; password_hash: string}[]>`
      SELECT c.id AS character_id, a.username, a.password_hash FROM accounts a
      JOIN characters c ON c.account_id = a.id
      WHERE a.username_key = lower(${input.username}::text COLLATE "C")`;
    const hash = row?.password_hash ?? await (this.dummy ??=
      Bun.password.hash(crypto.randomUUID(), "argon2id"));
    const matches = await Bun.password.verify(input.password, hash);
    if (!row || !matches) return null;
    return { characterId: row.character_id, username: row.username };
  }

  async ready() {
    try {
      await this.db`SELECT id FROM accounts LIMIT 0`;
      return true;
    } catch {
      return false;
    }
  }

  async register(input: Registration) {
    if (!isRegistration(input)) throw new TypeError("Invalid account details");
    const hash = await Bun.password.hash(input.password, "argon2id");
    return this.db.begin(async tx => {
      const [account] = await tx<{ id: number }[]>`
        INSERT INTO accounts (username, password_hash) VALUES (${input.username}, ${hash})
        ON CONFLICT (username_key) DO NOTHING RETURNING id`;
      if (!account) return false;
      await tx`
        WITH created AS (
          INSERT INTO characters (account_id) VALUES (${account.id}) RETURNING id
        )
        INSERT INTO wallets (character_id) SELECT id FROM created`;
      return true;
    });
  }
}

// There is only one local peer. Limit total work before allocating memory for password hashes.
export class RegistrationLimit {
  private starts: number[] = [];
  private active = 0;

  enter(now = Date.now()) {
    this.starts = this.starts.filter(time => now - time < 60_000);
    if (this.starts.length >= 12 || this.active >= 2) return false;
    this.starts.push(now);
    this.active++;
    return true;
  }

  leave() {
    this.active--;
  }
}
