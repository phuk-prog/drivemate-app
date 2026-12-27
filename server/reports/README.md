# Shared reports: the server

What one driver reports (a crash, a queue, a mobile camera), others are warned of. **It is not running anywhere.** The app shares nothing until
somebody puts a server's address in Settings, Navigation, Advanced, "Reports shared with other drivers".

It is written for Cloudflare Workers with a D1 database. It has not been run yet.

1. Make a Cloudflare account. In this folder: `npx wrangler login`
2. `npx wrangler d1 create drivemate-reports`, and put the id it prints in `wrangler.toml`
3. `npx wrangler d1 execute drivemate-reports --remote --file schema.sql`
4. `npx wrangler secret put SECRET`, and type a long random text. Keep it out of GitHub
5. `npx wrangler deploy`. The address it prints goes in the app

**What it keeps:** what, where, which way, when, and a mark that changes every day and only says that two reports came from the same place on the
internet. All of it is deleted when the report is over (1 hour for traffic, 30 days for a pothole). Cloudflare itself sees the internet
addresses of those who ask.

**What to settle before others use it:** a privacy notice (reports are personal data under UK law for as long as they can be tied to somebody),
who answers for it, and what to do about false reports. For now 20 an hour from one place is the limit, and the app says how many drivers have reported a thing.
