# How changes get made

Murmur follows the flow the whole stack shares. Wolfram holds the canonical write-up, [docs/flow.md](https://github.com/ewanc26/wolfram/blob/main/docs/flow.md), and the agent-facing version is the `flow` block in [AGENTS.md](../AGENTS.md), which is copied from Wolfram byte for byte. I do not repeat them here. This page is only what Murmur adds.

## What Murmur adds

| Rule | Where it is enforced |
|---|---|
| A change to `src/` carries a `CHANGELOG.md` line under `[Unreleased]` and a change to the README, `AGENTS.md` or `docs/`. Opt out only with `Changelog: none (reason)` or `Docs: none (reason)` in the description. | `flow / extras`, from [`tools/flow-extra.sh`](../tools/flow-extra.sh). [`tools/flow-extra-selftest.sh`](../tools/flow-extra-selftest.sh) breaks each rule on purpose and runs in the same job. |
| XRPC, OAuth pairing and HTTP transport go through Wolfram, and crypto stays in the two files that carry Cobalt's RNG and session store. | `shared-logic` job, [`tools/check-shared-logic.sh`](../tools/check-shared-logic.sh) and its self-test. |
| Nothing reaches `main` without a pull request. | Branch protection, which only I can set. Until then `direct-push-guard` turns a direct push into a red `main`. |
| A release is cut from `main`, with green CI, and matches `version.h` and the changelog. | `tools/release.sh` and `tools/publish.sh` refuse otherwise (publish also refuses a commit whose `host-tests` or `wuhb` are not green); the `release-check` workflow reads `version.h` and calls Wolfram's reusable release check pinned to v0.44.1, which refuses a `v*` tag that is off `main`, not green, or mismatched. |

`CI gate` in `ci.yml` aggregates `host-tests`, `wuhb` and `shared-logic`, so a new gating job is added to its `needs` list and nothing else.

## Issue forms and labels

The forms in `.github/ISSUE_TEMPLATE/` and `.github/labels.yml` are Wolfram's, and `flow / labels and metadata` fails if they drift. Murmur does not carry `tools/repo_sync.py`, because it would be a second copy to keep in step. To refresh the forms, run it from a Wolfram checkout: `python3 <wolfram>/tools/repo_sync.py forms apply --repo ewanc26/murmur --canon <wolfram>/.github/ISSUE_TEMPLATE`. Only the area options are Murmur's, and they come from `.github/labels.yml`.

## Merging

Rebase merge only. Every commit lands on `main` as I wrote it, so each one builds and passes tests on its own, and review fixes are real `fix(scope): ...` commits.

## Releases

Notes go under `## [Unreleased]` in `CHANGELOG.md` as part of the pull requests that make the changes. The steps, including signing, are in [releasing.md](releasing.md).
