# Creatora OBS Companion — Releases and CI

## Calendar versioning

Versions use `YY.MM.V`: two-digit UTC year and month, followed by a positive release counter reset to 1 each month. Git tags retain the existing `v` (stable) and `t` (test) prefixes.

## Test versus stable tags

- `tYY.MM.V` (e.g. `t26.12.1`): build the three Windows x64 targets **only** (OBS 32.1.2, OBS 32.2.2, and OBS 33.0.1). Publish their ZIPs and SHA-256 checksums as a GitHub **prerelease**. macOS/Linux jobs are skipped.
- `vYY.MM.V` (e.g. `v26.12.1`) publishes Windows packages first. Once the experimental jobs finish, the workflow attaches the available macOS and Linux packages and SHA-256 files to both the Companion release and its Creatora mirror.
- Pushes to `main`: automatically run all existing CI jobs without publishing a release.
- Feature-branch pushes and pull requests: **no automatic builds**.
- Manual workflow dispatch (`Actions` → `Build and release OBS Companion` → `Run workflow`): select any branch, including feature branches, to build on demand without publishing a release.

Windows builds read the matching official OBS Qt version, compile against that OBS version, and package exactly two DLLs in the required OBS-version-specific layout. Stable/test tags both embed `YY.MM.V` (without `v` or `t`) into the plugin. Thus a test release `t26.12.1` and stable release `v26.12.1` both embed version `26.12.1`.

## Usage

```bash
git switch main
git pull --ff-only
git tag t26.12.1
git push origin t26.12.1
```

After validating the Windows test release, create the stable tag from the desired commit:

```bash
git switch main
git pull --ff-only
git tag v26.12.1
git push origin v26.12.1
```

GitHub Releases uses `--prerelease` for test tags so test builds do not replace the latest stable release shown to normal users. A tag name must be unique; move to a higher test version (e.g. `t26.12.2`) for another test instead of overwriting published tags.

**Important:** Stable builds only show prereleases when users opt into experimental updates. Test each release inside the target OBS runtime.

## Experimental platforms

The experimental jobs target OBS 33 on Apple Silicon (arm64, including M4) and Linux x86_64. macOS produces a per-user `.pkg` installer and Linux produces a `.tar.gz` archive. Both include a separate `.sha256` file. Ordinary CI keeps these files in Actions. Stable tag builds also upload them to GitHub Releases. Test tags remain Windows-only.

### Sharing the CreatoraWave Mac

Stable tag pushes check for an online, idle runner with the `self-hosted`, `macOS`, `ARM64` and `obs-sdk-26` labels. The lookup runs on GitHub-hosted Ubuntu. Without access, an idle match or a token, the ARM64 build uses GitHub-hosted `macos-26`. Branch builds and manual runs always use hosted Macs.

1. Check Companion's **Settings → Actions → Runners**. For an organization runner, grant only the intended repositories access through its runner group. A runner registered solely to CreatoraWave needs an organization registration or a separate runner installation for Companion.
2. Provide `MACOS_RUNNER_TOKEN` to Companion as an Actions secret with **Self-hosted runners** read access for the organization. The selector checks organization groups visible to this repository and their workflow restrictions. Directly registered repository runners are a fallback and require **Administration** read access for this repository. A CreatoraWave repository secret is scoped to that repository.
3. Add the custom `obs-sdk-26` label only after the isolated runner account has Xcode with macOS SDK 26 or newer, CMake 3.28 or newer, Python 3 with pip and Git on its PATH. Verify with `xcrun --sdk macosx --show-sdk-version`, `cmake --version` and `python3 -m pip --version`. The Qt action uses the existing Python installation on self-hosted Macs and installs Qt under the runner temporary directory. Allow only trusted release workflows to run on the machine. Keep public repositories on hosted runners unless the self-hosted environment is isolated from credentials and other workloads.

The selected Mac builds OBS development libraries and Companion for ARM64. Companion inherits the minimum macOS version from the OBS CMake cache. Packaging checks the binaries with `lipo` and signs Qt WebSockets and the Secure Transport TLS backend before signing the plugin with `codesign --options runtime --sign -`. Apple’s `pkgbuild` creates the component and `productbuild` restricts installation to `CurrentUserHomeDirectory`. This makes the component path relative to the user's home, so OBS finds the bundle under `~/Library/Application Support/obs-studio/plugins/`. CI verifies the domain as well as the component path. The installer itself is unsigned and unnotarized. No Apple account or signing certificate is required. Before upload, CI expands the installer, checks the destination, verifies hardened runtime and the ad hoc signatures and checks the plugin's minimum macOS version against OBS. The TLS smoke test restricts Qt's plugin search to the extracted bundle and requires a working Secure Transport backend.

Windows publication proceeds independently of experimental builds. Check the **Attach experimental macOS and Linux packages** job for missing packages or checksum errors. Both release pages receive the archives, checksums and detached signatures. Existing package assets must match their published digests. Only `latest.json` is refreshed after the experimental uploads. The Windows updater uses only signed Windows ZIPs.

**Manual builds:** `workflow_dispatch` remains available on any selectable branch; ensure the workflow file exists on the selected ref. Manual dispatch never publishes a release because the publishing job requires a tag `push` event.

## Why OBS 32 currently has two archives

The OBS 32.1.2 runtime uses Qt 6.8.3 and OBS 32.2.2 uses Qt 6.11.1.
A single OBS 32 build is desirable and may be possible using an older Qt
baseline, but the v0.1.8 OBS 32.1 build does not load in OBS 32.2.2.
For now, retain and label both packages until both clean portable runtimes
pass loading and functional tests for a shared binary. Do not remove
compatibility variants based only on CMake compile success.

## In-app update channels

- Test builds from `tYY.MM.V` tags compile with `CREATORA_RELEASE_CHANNEL=test`. The companion checks the GitHub Releases list and considers both official `tYY.MM.V` prereleases and `vYY.MM.V` stable releases. It selects the highest calendar version and prefers a stable release when both channels have the same version. A test build can therefore upgrade to the stable release of its own version.
- Stable builds from `vYY.MM.V` tags first fetch `/releases/latest/download/latest.json` from the Companion repository. The manifest initially lists the Windows assets. After native publication it also lists available Mac and Linux archives, checksums and signatures. Missing or invalid manifests fall back to the GitHub Releases API. Successful checks are cached separately per channel for 15 minutes within OBS. API rate limits pause API requests until the displayed local retry time. Users can opt into test releases in Settings → Updates and switch back without a downgrade.
- Non-tag/manual builds default to stable update checks. Local builds can opt in using `./scripts/build-obs33.ps1 -ReleaseChannel test` (with the usual OBS SDK arguments).
- No update is shown when the selected release is older than the running build or is the same test version. Both channels preserve manual installation.

## Release package signing

The first trusted build needs a manual installation. Configure the GitHub Actions secret `CREATORA_UPDATE_PRIVATE_KEY` with a dedicated RSA PEM private key (3072 bits or larger, exponent 65537) and the Actions variable `CREATORA_UPDATE_MODULUS` with the Base64 big-endian public modulus. Only the public modulus goes into Windows builds. Protect release tags and restrict signing credentials to trusted workflows. Never commit the private key. Changing this key requires another manual bootstrap.

For an existing public key, derive the variable with `openssl rsa -pubin -in public.pem -noout -modulus | cut -d= -f2 | xxd -r -p | openssl base64 -A`. When neither setting exists, releases remain manual. A partial or mismatched configuration fails publication.

GitHub-hosted Ubuntu signs the Companion tag, exact package filename and lowercase SHA-256 digest separated by LF with no trailing newline. The mirror uses the same signatures and original `v` tag. The Windows updater verifies these before offering a restart and again before installation. Mac and Linux installation is manual. The Mac bundle retains its separate Apple ad hoc signature.

To verify a downloaded stable package, place its `.sig` alongside it and use an independently trusted release public key in PEM format. Set `tag` and `file` to match the download.

```sh
tag=v26.12.28  # Substitute the actual package release tag.
file="creatora-obs-companion-$tag-obs33.0-macos-arm64-experimental.pkg"
digest=$(openssl dgst -sha256 -r "$file" | cut -d' ' -f1)
printf '%s\n%s\n%s' "$tag" "$file" "$digest" |
  openssl dgst -sha256 -verify public.pem -signature "$file.sig"
```

| Running OBS | Qt runtime | Windows x64 package |
|---|---|---|
| 32.1.x | 6.8.x | 32.1 |
| 32.2.x | 6.11.x | 32.2 |
| 33.0.x and 33.1.x | 6.11.x | 33.0 |

The build matrix pins exact SDK versions. Stable ZIPs use the series number. For a dedicated preview, pass the exact OBS version (for example `33.1.0-beta1`) to `package-release.ps1 -ObsVersion` with that preview's build and runtime. The updater checks for the exact preview suffix in the selected Companion release, then the stable series and finally the old patch-specific name. It prefers complete signed packages. A failed signature check stops installation. Unknown runtime combinations and unsigned packages require manual review.

The Windows x64 Qt dependency hashes in OBS's `CMakePresets.json` match within 32.1.0–32.1.2, within 32.2.0–32.2.2 and across 33.0.0, 33.0.1 and 33.1.0-beta1. Recheck the hashes, Qt versions and actual plugin loading before extending these rules.

Windows PowerShell must permit local scripts and the user must have write access. The helper waits for OBS to exit, checks that the OBS executable and plugin have not changed, then replaces files with adjacent backups. If replacement fails, it attempts to restore the previous files. OBS 32 shares dependencies with other plugins, so different dependency files require manual installation. A successful replacement leaves `.bak` files for recovery. The result appears on the next launch.

Portable OBS paths are resolved relative to the OBS executable directory. An explicit restart preserves the portable flag and can reopen the previous installation after a failed update if OBS and the original plugin still match their recorded hashes. Installing on normal exit keeps OBS closed.

For offline tests, build and run `update-target-test` and run `powershell.exe -NoProfile -File tests/update-helper.ps1`. The latter uses a temporary key, disposable install directories and a simulated OBS launch.
