const sources: string[] = JSON.parse(await Bun.stdin.text());
const pages = sources.map((source) => Bun.markdown.html(source, { tagFilter: true }));
process.stdout.write(JSON.stringify(pages));
