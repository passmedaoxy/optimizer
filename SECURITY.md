# Security policy

Optimizer runs as administrator and changes Windows settings, so security problems matter. Thanks for looking.

## Supported versions

Only the latest release gets fixes. Optimizer updates itself: click **Update** on the notice card, or type `update` on the Output page.

## Reporting a problem

Please report it privately, not in a public issue or on the Discord's help forum, so it can be fixed before anyone else learns about it:

- **On GitHub:** the **Security** tab, then **Report a vulnerability** ([direct link](https://github.com/passmedaoxy/optimizer/security/advisories/new)).
- **On Discord:** join the [Discord](https://discord.gg/ryAK6gpr49) and DM me. I'm the server owner.

Include your Optimizer version, your Windows version, what you found, and how to make it happen again.

## What counts

- Anything that lets someone else run code or change your PC through Optimizer, its updater, presets or settings files
- A way to make Optimizer download or run something that isn't the official release
- A way for another program on the PC to get administrator rights through Optimizer
- A setting Optimizer changes and doesn't put back, or a setting it changes that it shouldn't touch
- Personal information in logs or reports that should have been removed
- A fake copy of Optimizer being passed around

A tweak that doesn't help, or one that's slower on your PC, isn't a security problem: post it in the Discord's help forum or open a bug report.

One thing Optimizer can't protect you from is a program that's already running on your PC and swaps `optimizer.exe` itself. If you're worried about that, keep it in a folder only administrators can change, like `C:\Program Files\Optimizer`. Updates still work there.

## What happens next

I'll reply within a few days, fix it in an update, and credit you in the release notes if you'd like.
