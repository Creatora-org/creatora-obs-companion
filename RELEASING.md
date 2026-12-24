# Creatora OBS Companion — Releases and CI

## Calendar versioning

Versions use `YY.MM.V`: two-digit UTC year and month, followed by a positive release counter reset to 1 each month. Git tags retain the existing `v` (stable) and `t` (test) prefixes.

## Test versus stable tags

- `tYY.MM.V` (e.g. `t26.12.1`): build the three Windows x64 targets **only** (OBS 32.1.2, OBS 32.2.2, and OBS 33.0.1). Publish their ZIPs and SHA-256 checksums as a GitHub **prerelease**. macOS/Linux jobs are skipped.
- `vYY.MM.V` (e.g. `v26.12.1`): build all Windows targets **and** run experimental macOS and Linux CI. Publish the Windows ZIPs and checksums as a normal GitHub Release. The experimental artifacts remain in Actions, not the release.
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

**Important:** The plugin's update check uses GitHub's latest stable Release endpoint; test prereleases will not be advertised to ordinary users. Test releases still need manual installation and testing inside the target OBS runtime.

## Experimental platforms

The macOS and Linux jobs currently use `continue-on-error` and publish build artifacts for engineering validation only. They do not produce a verified installation package or appear in either GitHub Release type. They run for stable tags and ordinary CI, but skip on test tags.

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
- Stable builds from `vYY.MM.V` tags default to `/releases/latest`. Users can opt into test releases in Settings → Updates and switch back without a downgrade.
- Non-tag/manual builds default to stable update checks. Local builds can opt in using `./scripts/build-obs33.ps1 -ReleaseChannel test` (with the usual OBS SDK arguments).
- No update is shown when the selected release is older than the running build or is the same test version. Both channels preserve manual installation.

## Windows update signing

The first trusted build needs a manual installation. Configure the GitHub Actions secret `CREATORA_UPDATE_PRIVATE_KEY` with a dedicated RSA PEM private key (3072 bits or larger, exponent 65537) and the Actions variable `CREATORA_UPDATE_MODULUS` with the Base64 big-endian public modulus. Only the public modulus goes into Windows builds. Protect release tags and restrict signing credentials to trusted workflows. Never commit the private key. Changing this key requires another manual bootstrap.

For an existing public key, derive the variable with `openssl rsa -pubin -in public.pem -noout -modulus | cut -d= -f2 | xxd -r -p | openssl base64 -A`. When neither setting exists, releases remain manual. A partial or mismatched configuration fails publication.

CI signs the tag, ZIP filename and lowercase SHA-256 digest separated by LF with no trailing newline. Each archive needs both `.sha256` and `.sig` assets. The updater verifies these before offering a restart and again before installation.

| Running OBS | Qt runtime | Windows x64 package |
|---|---|---|
| 32.1.x | 6.8.x | 32.1 |
| 32.2.x | 6.11.x | 32.2 |
| 33.0.x and 33.1.x | 6.11.x | 33.0 |

The build matrix pins exact SDK versions. Stable ZIPs use the series number. For a dedicated preview, pass the exact OBS version (for example `33.1.0-beta1`) to `package-release.ps1 -ObsVersion` with that preview's build and runtime. The updater checks for the exact preview suffix in the selected Companion release, then the stable series and finally the old patch-specific name. It prefers complete signed packages. A failed signature check stops installation. Unknown runtime combinations and unsigned packages require manual review.

The Windows x64 Qt dependency hashes in OBS's `CMakePresets.json` match within 32.1.0–32.1.2, within 32.2.0–32.2.2 and across 33.0.0, 33.0.1 and 33.1.0-beta1. Recheck the hashes, Qt versions and actual plugin loading before extending these rules.

Windows PowerShell must permit local scripts and the user must have write access. The helper waits for OBS to exit, checks that the OBS executable and plugin have not changed, then replaces files with adjacent backups. If replacement fails, it attempts to restore the previous files. OBS 32 shares dependencies with other plugins, so different dependency files require manual installation. A successful replacement leaves `.bak` files for recovery. The result appears on the next launch.

For offline tests, build and run `update-target-test` and run `powershell.exe -NoProfile -File tests/update-helper.ps1`. The latter uses a temporary key and disposable install directories.
