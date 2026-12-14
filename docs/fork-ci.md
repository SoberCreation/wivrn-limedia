# The fork's CI

`.github/workflows/fork.yml` (shown as "Fork client") builds the Linux headset
client, CMake preset `frame`, for aarch64 in the steamrt4 SDK container on a
GitHub arm runner. It follows the "Steam Frame" job of upstream's `Build.yml`.
It makes no release, publishes to no store, signs nothing and uses no secrets.

| Job | Video decoder | Artifact | If it fails |
|---|---|---|---|
| `Headset client (v4l2)` | V4L2 hardware decoder (the preset's default) | `wivrn-frame-client-v4l2` | the run fails |
| `Headset client (ffmpeg)` | ffmpeg software decoder, `-DWIVRN_USE_V4L2=OFF` | `wivrn-frame-client-ffmpeg` | the run still succeeds |

A green run therefore does not say that the ffmpeg build passed: look at its job.

## Starting it

It runs on every push to `limedia` and to branches named `ci/**`.

It can also be started by hand, but GitHub only allows that once `fork.yml` is
on the repository's default branch:

```sh
gh workflow run fork.yml -R SoberCreation/wivrn-limedia --ref limedia
```

## Fetching the artifact

```sh
gh run list -R SoberCreation/wivrn-limedia --workflow fork.yml
gh run view <run-id> -R SoberCreation/wivrn-limedia
gh run download <run-id> -R SoberCreation/wivrn-limedia \
    -n wivrn-frame-client-v4l2 -D build-frame-client
```

The artifact is the install tree (`usr/bin/wivrn`, `usr/share/...`). Artifacts
do not keep file permissions, so run `chmod +x usr/bin/wivrn` after unpacking.
They are kept for 30 days.

The version shown by the client comes from `git describe`. The fork on GitHub
has no tags, so it is a bare commit hash.

## Upstream's workflows

`Build.yml`, `APK-Release.yml`, `Format.yml` and `Locales.yml` stay in the tree
unchanged, so that following upstream stays easy. They are disabled in the
fork's Actions settings instead:

```sh
gh workflow list -R SoberCreation/wivrn-limedia --all
gh workflow disable Build.yml -R SoberCreation/wivrn-limedia
```

A workflow file that upstream adds later starts out enabled and has to be
disabled the same way.
