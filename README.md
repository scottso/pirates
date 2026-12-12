# signing

This branch signs the macOS build. It holds no game source, only:

- `.github/workflows/sign-macos.yml`: the workflow.
- `macos/sign/resign.sh`: copied from the `macos-metal` branch of the upstream project; it re-signs, notarizes and staples.
- this file.

It is an orphan branch on purpose: the upstream workflows (`macos.yml`, `release.yml`) do not exist on this branch, so as the default branch it
schedules nothing of theirs. They still exist on the fork's other branches (`main` and any pushed tag), so once Actions is enabled, disable them
under Actions (select the workflow, Disable) and do not push upstream tags to the fork: its own `release.yml` would create draft releases there.
Do not use "Sync fork" on this branch: it would merge upstream `main` into it.

## What it does

Upstream's `release.yml` builds an ad hoc signed `Pirates64-macOS-arm64.zip` when a `v*` tag is pushed. Every 15 minutes
the `detect` job (no secrets) looks for the newest successful upstream tag run that this fork has not signed yet, and
checks that its macOS job succeeded (the run itself may have failed on Linux) and that it built exactly the commit the upstream tag names.
Only plain `v1.2.3` tags (digits and dots) are signed, because the bundle version is the tag with anything else dropped. If there is one, the `sign` job starts and waits
for your approval. After you approve it: it downloads the upstream artifact (or, when the 14-day artifact has expired,
the zip from the published upstream release, checked against that release's `SHA256SUMS.txt`; this is weaker provenance, since a maintainer can replace
a release asset, and the release notes say which input was used), checks the bundle (version equals the tag, bundle id, signature verifies),
imports your certificate into a temporary keychain, runs `resign.sh` (sign, notarize, staple), checks the result
(`spctl` says Notarized Developer ID, `stapler validate`, the team id equals the pinned one) and publishes a release on this
fork, `Pirates64-macOS-arm64-signed.zip` plus `SHA256SUMS.txt`, whose notes give the upstream run, the input and output
SHA-256, and that only signatures changed. Nothing is built here.

## One-time setup

1. Make `signing` the fork's default branch (schedules run only from the default branch).
2. Settings, Actions: enable Actions for the fork.
3. Settings, Environments: create `signing`. Required reviewers: you. Prevent self-review: off. Deployment branches: selected branches, `signing` only.
4. Add these as secrets of the `signing` environment (not repository secrets), so only an approved job on `signing` sees them:

   | Secret | Value |
   |---|---|
   | `MACOS_CERT_P12_BASE64` | `base64 -i DeveloperID.p12 \| pbcopy` (Developer ID Application certificate and key exported from Keychain Access) |
   | `MACOS_CERT_PASSWORD` | the password you gave the p12 on export |
   | `NOTARY_KEY_P8_BASE64` | `base64 -i AuthKey_XXXX.p8 \| pbcopy` (App Store Connect API key) |
   | `NOTARY_KEY_ID` | the key's id |
   | `NOTARY_ISSUER_ID` | the issuer uuid from the App Store Connect keys page |
   | `APPLE_TEAM_ID` | your 10-character team id; the job fails if the certificate's team differs |

5. Turn on GitHub mobile notifications so the approval request reaches you.
6. The `xcode-27` runner label (as in upstream's `release.yml`) must be available to the fork.

## Dry run

Ad hoc identity, no notarization, no environment, no secrets, no release; the result is a workflow artifact for 3 days.

    gh workflow run sign-macos.yml --repo <you>/pirates --ref signing -f dry_run=true -f run_id=<upstream run id> [-f tag=v1.2.3]

With `run_id` and no `tag` the version check is skipped (dry runs only; a real run needs the tag). With neither input, the
newest verified tag run is used. A real run of a specific tag: `-f tag=v1.2.3` (and optionally `-f run_id=...`); it still
needs the approval and is checked against the upstream tag.

## Test mode

A manual end-to-end check, kept permanently. Upstream releases are tagged `v*`, but this runs the real `sign` job (environment approval,
secrets, temporary keychain, team pin, notarization, all post-checks) on a non-tag upstream run without publishing a real release.
Run it after:

- renewing the certificate (the current one expires January 2028);
- rotating the .p12 or the notarization key;
- runner image changes;
- upstream changes to `release.yml`.

Steps:

1. Pick a recent upstream `release.yml` run with an unexpired macos artifact. Run artifacts expire after 14 days, so it must be recent.
2. Start it:

       gh workflow run sign-macos.yml --repo scottso/pirates --ref signing -f run_id=<an upstream release.yml run with an unexpired macos artifact> -f test_release=true

3. Approve the run in the `signing` environment.
4. Verify the prerelease `signing-test-<run_id>` (titled "TEST ONLY").
5. Delete it:

       gh release delete signing-test-<run_id> --repo scottso/pirates --cleanup-tag -y

It needs `run_id` and excludes `dry_run` and `tag`. Still checked: the run is in Pannoniae/pirates, is `release.yml`, its macOS job succeeded,
the bundle id and the ad hoc signature. Skipped: push event, tag commit and version-equals-tag. The input is the run's artifact only (no release fallback).
The result is a PRERELEASE, never a `v*` tag, so detection ignores it.
Every test-mode piece in the workflow sits between `TEST MODE` and `END TEST MODE` comments.

## Security model

- The upstream artifact is untrusted input. The only things taken from the fork's environment are the secrets, and only
  the `sign` job gets them: it needs the `signing` environment, which only runs from the `signing` branch and only after
  you approve. Nothing runs from a pull request or from upstream code; the checked-out code is this branch.
- The job to approve names the tag and run. Look at the upstream run and tag before approving; approving means "sign
  what upstream built for this tag". The detect step already verified that the run is a successful push run of a `v*` tag
  and that its commit is the tag's commit.
- `permissions: {}` at the top; `detect` has `contents: read`, `actions: read`; `sign` has `contents: write` (to
  publish the release); `dry` has `contents: read`.
- Only `run:` steps and the two actions upstream pins (checkout, upload-artifact), at the same commit SHAs; checkout does not
  persist credentials. No `set -x`; the keychain password and the certificate name are masked; the team id is a secret.
- The certificate and API key exist as files only in `$RUNNER_TEMP` (mode 600), the certificate in a temporary keychain
  with a one-hour lock timeout; an `always()` step deletes the keychain and both files and restores the keychain search list.
- The runner is a CI host, not a hardware-isolated machine: anyone who can change this branch can change what the
  approved job runs. Keep the fork's write access to yourself.

## Behaviour to know

- Rejecting an approval request does not mark the tag done: the next tick requests it again. Disable the workflow to stop.
- GitHub pauses schedules in a repository after 60 days without repository activity. There is no keep-alive here: re-enable
  the workflow (or run it once by hand) when that happens.
- Signing runs are serialised per tag (concurrency group on the sign job), so ticks and manual runs for different tags do not cancel each other;
  detection also skips while a run waits for approval. A manual run with explicit inputs does not skip.
- If a release for the tag already exists on this fork as a draft, publishing fails rather than uploading into it.
- A tag whose release on this fork already has `Pirates64-macOS-arm64-signed.zip` is skipped. A manual run re-uploads
  over an existing release (`--clobber`).
