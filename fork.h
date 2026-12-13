// fork.h: what makes a build "official Optimizer": where it updates from, whose name is on it,
// where its links go. Forking Optimizer? Change these first, so your builds update from your
// own GitHub releases instead of replacing themselves with the official ones.
//
// Also yours to set up (both optional):
//   - Feedback, crash and freeze reports go to the address in engine/webhook_secret.h, which
//     isn't in the repo. Without it a build simply has no feedback. relay/README.md shows how
//     to run your own relay.
//   - VERSION (repo root) is what installed copies' update check reads from your main branch:
//     bump it only once a release and its exe are up.
#pragma once

// owner/name of the GitHub repo that releases, release notes and VERSION come from
#define OPT_GITHUB_REPO      "passmedaoxy/optimizer"
// the exe attached to each release (the updater downloads releases/latest/download/<this>)
#define OPT_RELEASE_ASSET    "optimizer.exe"
// who makes it: the exe's Properties > Details, the signature on the Christmas letter, and the
// folder in ProgramData where the original settings are kept (so don't change it between releases)
#define OPT_PUBLISHER        "passmedaoxy"
// the Discord button on About and Feedback; "" hides it
#define OPT_DISCORD_INVITE   "https://discord.gg/ryAK6gpr49"

// helpers: the same strings as wide (L"...") literals
#define OPT_W_(s) L##s
#define OPT_W(s)  OPT_W_(s)
