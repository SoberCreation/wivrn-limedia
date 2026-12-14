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

It can also be started by hand, on any branch that has the file:

```sh
gh workflow run fork.yml -R SoberCreation/wivrn-limedia --ref limedia
```

GitHub documents that this needs `fork.yml` on the default branch. Here it also
worked from a `ci/` branch while the default branch (`master`) did not have the
file, after a push had registered the workflow. The "Run workflow" button on the
website does need the default branch.

## Fetching the artifact

```sh
gh run list -R SoberCreation/wivrn-limedia --workflow fork.yml
gh run view <run-id> -R SoberCreation/wivrn-limedia
gh run download <run-id> -R SoberCreation/wivrn-limedia \
    -n wivrn-frame-client-v4l2 -D build-frame-client
```

The artifact is the install tree (`usr/bin/wivrn`, `usr/share/...`), kept for 30
days. If `usr/bin/wivrn` is not executable after unpacking, `chmod +x` it.

The ffmpeg build also needs `libavcodec.so.61`, `libavutil.so.59` and
`libswscale.so.8` on the machine that runs it.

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

GitHub can only disable a workflow once it has registered it, which happens the
first time it is triggered. `APK-Release.yml` runs on pushes to `master` only,
so it is not registered yet. Its jobs need the repository variable `APK_ONLY`,
which is not set, so they are skipped. Disable it once it shows in the list.

A workflow file that upstream adds later starts out enabled and has to be
disabled the same way.
