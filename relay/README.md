# Feedback relay

Optimizer sends feedback, crash reports and freeze reports to this Cloudflare Worker
(`feedback-worker.js`) instead of straight to Discord. The Worker holds the Discord webhook
as a secret, so the exe only contains the Worker's address: nobody can pull the webhook out
of the app and delete it or spam it with pings.

## Set up (free Cloudflare account, no installs)

1. dash.cloudflare.com > Workers & Pages > Create > Create Worker. Name it `optimizer-feedback`, Deploy.
2. Edit code: replace everything with `feedback-worker.js`, Deploy.
3. In Discord: make a new webhook in a private channel only you can see. Copy its URL.
4. Worker > Settings > Variables and Secrets > Add > type Secret, name `DISCORD_WEBHOOK`, value the webhook URL. Deploy.
5. Put the Worker's address (`https://optimizer-feedback.<you>.workers.dev`) in `engine/webhook_secret.h`
   as `FEEDBACK_WEBHOOK_URL_VALUE` and rebuild.
6. Send a feedback from the app to check it arrives, then delete the old webhook in Discord
   (every exe from before the relay has that one in it).

## Stronger rate limit (optional)

Without it, the Worker limits each IP to 3 reports a minute per Worker instance, which is
loose. Cloudflare's rate limiting binding is shared across instances. It needs
`wrangler.toml` and `npx wrangler deploy` (Node.js):

```toml
name = "optimizer-feedback"
main = "feedback-worker.js"
compatibility_date = "2026-10-01"

[[ratelimits]]
name = "LIMITER"
namespace_id = "1001"
simple = { limit = 3, period = 60 }
```

Discord also limits a webhook to about 30 messages a minute, so the worst a spammer can do
is fill the channel, and you can swap the webhook in step 4 without a new Optimizer build.
