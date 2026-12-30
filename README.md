> **Updates** — See [RELEASING.md](RELEASING.md) for Windows release targets, signing and automatic installation.

# Creatora OBS Companion — OBS Studio 32 and 33

Windows x64 is the primary platform. Stable releases also include experimental OBS 33 packages when their builds succeed. These require manual installation with OBS closed.

- **macOS (Apple Silicon)** — Download the `macos-arm64-experimental.pkg` installer. Verify the download, quit OBS, then run the installer for your account. It installs `creatora-obs-companion.plugin` in `~/Library/Application Support/obs-studio/plugins/` for the current user. The plugin uses ad hoc signing with hardened runtime. The installer has no Apple signature or notarization.
- **Linux x86_64** — Extract the `creatora-obs-companion` directory to `$XDG_DATA_HOME/obs-studio/plugins/` (normally `~/.local/share/obs-studio/plugins/`). The native build targets Ubuntu 26.04 and requires compatible Qt 6 WebSockets and FFmpeg libraries.

Use the accompanying `.sha256` file to check the archive. Signed releases also provide detached RSA signatures (`.sig`) for every platform. See [package verification](RELEASING.md#release-package-signing). Native loading and pairing have not been verified on macOS and Linux. Automatic installation remains Windows-only.

Native source plugin. The server API is specified separately in `docs/CODEX_SERVER_IMPLEMENTATION.md`; it must be implemented before pairing works.

## Upgrading on macOS

Quit OBS and back up your working plugin outside OBS. The v26.12.28 installer placed the bundle in the system Library, where OBS 33.0.3 does not discover modern plugin bundles. If you linked that bundle into your user plugins folder, move the link out of that folder before installing the new per-user package. Your Companion settings are stored separately.

If you have an older Companion version, download the first installer directly from [GitHub Releases](https://github.com/Creatora-org/creatora-obs-companion/releases) because older update checks only recognize archives.

## If macOS blocks Companion

Check the installed bundle in Terminal with OBS closed.

```sh
plugin="$HOME/Library/Application Support/obs-studio/plugins/creatora-obs-companion.plugin"
codesign --verify --deep --strict --verbose=2 "$plugin"
codesign --display --verbose=4 "$plugin" 2>&1 | grep Signature
```

Expect a successful verification and `Signature=adhoc`. If verification fails, replace the entire bundle using a freshly verified installer. Avoid merging plugin folders. If macOS reports an unidentified developer and you trust the verified download, use [Apple's per-item approval instructions](https://support.apple.com/en-us/102445) under **System Settings → Privacy & Security** if offered for Companion, then reopen OBS. A valid ad hoc signature does not establish an Apple-verified developer identity.

If OBS still cannot load the plugin, open **Help → Log Files → View Current Log** and look for `creatora-obs-companion`, `dlopen` or `Library not loaded`. Include those lines and your macOS and OBS versions in the report.

## Twitch dashboard OBS control

Open **Integrationen → OBS-Steuerung** in the Twitch dashboard. Enable source screenshots for the program preview, source movement for dragging unlocked sources, audio mute control for level meters and mute buttons, and output control for stream, recording, and virtual camera buttons. Configure these permissions on the paired device under **Mein Konto → OBS Companion**. Update the dashboard API and Companion together. Preview capture uses OBS's bundled WebSocket plugin in-process through Companion and needs no separate WebSocket connection.

## Status bar statistics

Open **Creatora Companion → Settings → Status bar** to choose which metrics appear at the bottom right of the OBS window. OBS RAM usage and missed render frames are enabled by default. You can also show skipped encoding frames, network-dropped stream frames, and average render time. Selections are saved locally. Frame counts use OBS counters and are independent of resets in the Statistics dock.

## Optional features

Open **Creatora Companion → Settings → Features** to enable or disable modules while OBS is running. Open enabled panels from the OBS **Docks** menu. Stop active destinations and finish recordings, splits and remuxes before disabling those features. Changing Allowed files briefly reconnects Companion to refresh the server inventory.

Enable **Auto reconnect main stream** under **Features**, then open **Auto reconnect main stream** in the settings sidebar. The initial delay (2 seconds) and maximum retries (60) override the OBS profile from the next stream start. OBS increases the delay on repeated failures. **Unlimited retries** uses the highest count OBS accepts. **Stop Streaming** cancels retries. With the feature off, OBS uses its own settings. Separate Multistream destinations keep their own retry settings.

**Reconnect after Twitch disconnect** is on by default. Turning it off disables retries for Twitch, including network drops. OBS cannot distinguish a network failure from a server disconnect. A normal stop or a service rejecting the stream may end the broadcast.

For optional alerts, connect Creatora Bot and grant the paired device **Stream-Abbrüche im Twitch-Chat melden** in the Creatora dashboard. This permission allows the device to supply chat text. Enable **Send a Twitch chat alert through Creatora Bot** in Companion. Edit each message locally using one line of up to 500 characters. Clearing a field restores its default.

OBS reports a disconnect without identifying the cause. Companion estimates which message to send when OBS starts retrying a Twitch stream.

- **Internet outage** applies when the system reports no internet, the Creatora connection recently dropped, or a connected Creatora server does not answer a ping within three seconds.
- **Twitch disconnect** applies when Creatora replies and the system does not report an outage. This can also indicate a problem on the route to Twitch.
- **Unclear cause** applies when the checks disagree or there is insufficient evidence.

The bot sends one message per outage, at most once per minute. If Companion loses its server connection, it can report the outage when it reconnects, up to two minutes after stream recovery. Stopping the stream clears pending alerts. Alerts require the updated server and never fall back to the broadcaster account.

**Settings → Updates** shows the running OBS and Qt versions and the selected Windows package. Signed updates can download in the background and install when OBS exits. Use **Restart OBS and update** when all outputs are idle. If no trusted matching package is available, check the linked release notes for manual installation. The existing plugin stays in place.

### Chat and Events

These docks connect directly to Twitch and YouTube. They start when OBS finishes loading, even without Creatora pairing. Losing the Creatora connection leaves both viewers running. Switching OBS profiles clears the feeds and loads the new profile's settings.

**Creatora Events** has All, Twitch and YouTube tabs. Click **+** to name a tab, choose a service and select one or more event types. **New subs / members** excludes gifts, resubs, milestones and upgrades. YouTube memberships are paid memberships, not channel follows. New tabs start with matches from the last 500 events. **Clear list** empties only the selected custom tab and leaves its filters active. **Remove tab** deletes that filter. Tab definitions are saved per OBS profile. Lists are session-only and each shows up to 500 entries.

**Creatora Chat** combines native chat in **All** and has separate Twitch and YouTube icon tabs. The gear saves font, size, timestamps, command visibility and a comma-separated bot display-name list per OBS profile. Browser fallback panels stay in their platform tabs and use the website’s own controls.

Twitch messages display channel and global badges. YouTube shows icons for owner, moderator, member and verified roles. To post, choose **Settings → Viewer → Chat access** for Twitch. Twitch offers **Send messages** (`user:write:chat`) or **Send messages and moderate**. In **All**, select a single destination. Platform tabs select it automatically. Press Enter or **Send**. A failed send keeps the draft.

To start a Twitch raid, select **Settings → Viewer → Twitch → Chat access → Send messages and raid** or **Send messages, moderate and raid** and authorize the broadcaster account. Both options request `channel:manage:raids`. In Twitch chat, enter `/raid channel` or `/raid @channel`. Companion requests a raid directly through Twitch. Click **Open Twitch raid controls** and select **Raid Now** in the broadcaster’s Twitch chat to send viewers early. Sign in as the broadcaster if prompted. **Open in browser** uses your regular browser session. Without OBS browser panel support, the button opens the browser directly. Otherwise the raid proceeds when Twitch’s 90-second countdown expires unless canceled. A failed request keeps the command in the composer.

For optional moderation, choose **Send messages and moderate**, then switch on **Mod** in the dock. Hover over the icons for permanent ban, 60-second timeout, warning (Twitch only) and delete. Confirm each action or enter a warning reason. Twitch moderation adds `moderator:manage:chat_messages`, `moderator:manage:banned_users` and `moderator:manage:warnings`. For YouTube, **Settings → Viewer → YouTube → Chat access → Send messages and moderate** requests `youtube.force-ssl` for posting, deleting messages, timeouts and bans. With Chat enabled, Twitch defaults to **Send messages, moderate and raid** and YouTube defaults to **Send messages and moderate**. Sign-in and reconnect reuse the last requested choice per OBS profile and provider, even after sign-out. Select **Read only** for viewing without sending or moderating. YouTube checks your channel role for moderation.

Open **Settings → Viewer** and choose **Sign in with Twitch**. Approve access as the broadcaster in your usual browser. Chat requests `user:read:chat`. Events requests `moderator:read:followers`, `channel:read:subscriptions`, `bits:read` and `channel:read:redemptions`. If you enable additional features later, choose **Reconnect Twitch** to grant the additional permissions.

Choose **YouTube → Chat access → Read only** to grant `youtube.readonly` for broadcast discovery and live chat. Without sign-in you can paste a public YouTube live link for the browser chat panel. No user-supplied app credentials are required.

The viewer uses the system browser and PKCE. It stores access tokens, refresh tokens, granted permissions and expiration times encrypted with Windows DPAPI for the current OBS profile. It renews sessions automatically. **Sign out** removes that provider’s saved login locally. For hosted YouTube, **Sign out** is under **Account**. **Account → Revoke YouTube access** revokes the grant across profiles and clears the current login on success. Use Google Account → Connections if revocation fails. Remove local logins on other profiles separately. The viewer does not read OBS OAuth tokens. The default YouTube flow uses Creatora for authorization, renewal and revocation only. Video and chat requests go directly to YouTube. If Creatora is offline, YouTube access lasts until the current access token expires.

#### Release configuration

The bundled Twitch client must be registered as **Public** with the exact redirect URI `http://localhost:17563/twitch`. Never bundle a confidential Twitch secret. For YouTube, enable YouTube Data API v3 and deploy the Companion YouTube routes to creatora.org with the existing Google web OAuth settings and stable encryption key. The browser returns to OBS on 127.0.0.1 port 17564. To use direct Google authorization instead, pass the path to the publisher’s Google **Desktop app** JSON file as `-DCREATORA_GOOGLE_DESKTOP_JSON=...` when configuring CMake. Installed-app credentials are distributed in the binary. Never use a web client or commit the JSON. Without this option the plugin uses the web flow.

### YouTube through Multistream

The viewer checks destinations every 15 seconds. When signed into YouTube it compares a running destination’s key locally with the streams bound to active broadcasts. The viewer sends neither the destination key nor its digest in discovery requests. When broadcasts overlap it chooses the latest start on the matching key, including unlisted streams. With no running output it uses the signed-in channel’s newest active broadcast.

For public chat, enter the broadcast URL under **YouTube live video** in the Multistream destination. An explicit link under **Viewer** overrides the destination link. Update it for each new video.

## Source Recording

Enable **Settings → Features → Source Recording** and open **Docks → Creatora Source Recording**. The module works locally without pairing. The default profile records Program and OBS audio track 1 to the Videos folder. Open **Settings** to choose an existing folder. Enter a new profile name to save a copy.

- Add up to ten video tracks from Program, scenes and individual video sources. Drag to reorder. Each track uses its own encoder. Choose an installed AV1, HEVC or H.264 encoder, bitrate target, output height and frame rate divisor. Hardware capacity can be lower than the OBS limit. Test the profile alongside your stream before a production recording.
- **Profile defaults** sets the shared video settings and AAC bitrate for this recording profile. New video tracks follow these defaults. Older tracks keep their settings as **Custom**. Choose **Use profile defaults for all video tracks** to switch them together, or **Video tracks → Edit → Use profile defaults** to switch one. Clear the checkbox to customize a source independently. Under **Audio tracks**, choose **Profile default** or a specific bitrate for each source or mix.
- Open **Rate control → Advanced** in either editor to choose the installed encoder's rate control, quality, preset and other supported controls. For example, x264 offers CRF and NVIDIA NVENC offers CQP. **Automatic** keeps the original CBR behavior and uses VBR where supported for tracks set to blank when hidden. An explicit rate control takes priority. Save the settings dialog to commit changes.
- Under **Video tracks**, check each source or scene that should record black frames while hidden on Program. Unchecked tracks keep recording. New tracks start unchecked. Existing tracks inherit the old profile setting until you save individual choices. Program and audio continue normally. Checked tracks use variable bitrate when supported. Preview alone does not count as visible. Sources covered by another layer or made transparent by a filter can still count as visible.
- Under **Audio tracks**, choose up to ten AAC tracks in any combination. OBS provides six mixer buses. Use individual sources for additional independent inputs. **OBS mix** uses the assignments under **OBS → Advanced Audio Properties**. **Source** records a single audio input from the current scene collection, even when it is excluded from all OBS mixes. Choose **Off** to skip a slot. Leave a name blank to use the input label.
- Individual tracks follow the source's filters, mute and volume. They stay connected across scene changes and record silence when the source supplies no audio. Selecting a source can keep it running while its scene is hidden. Companion leaves the OBS mix assignments unchanged.
- Start manually or follow streaming. Add named chapters from the dock or automatically on program scene changes. Assign **Creatora: Toggle source recording** and **Creatora: Add recording chapter** under OBS hotkeys. Pause is available when every frame rate divisor is 1. OBS can miss the resume timestamp on divided tracks.
- To bind a named chapter, open **Source Recording → Settings → Chapter hotkeys**, choose **Add label**, enter a name such as **Highlight**, and save. Under **OBS Settings → Hotkeys**, search for **Creatora: Chapter** and assign a shortcut to each label. Labels are shared across recording profiles. OBS saves shortcuts per OBS profile. Renaming a label keeps its shortcut. During recording, each press adds that chapter without clearing the manual title. Shortcuts are inactive while paused or finalizing.
- With up to six audio tracks, Hybrid MP4 writes one file directly. With seven to ten, Companion uses OBS x264 for a small blank timing track in a second temporary Hybrid MP4. After stopping, it combines the audio and original video tracks into one MP4 or MKV and discards the timing track.
- MKV and recordings with more than six audio tracks use OBS's bundled FFmpeg libraries to copy tracks and chapters without re-encoding. Allow space for the temporary recordings and the final file. Keep OBS open until conversion finishes. Temporary recordings are removed only after successful conversion.

Stop before switching scene collections or closing OBS. Chapters depend on successful MP4 finalization. OBS may include a final marker named Dummy. If a source is missing, reselect it in the track editor.

### Controlling Source Recording from JavaScript

Enable **Source Recording** and select a recording profile. Send `StartRecord` or `StopRecord` through the same vendor API as chapters.

```js
await window.obsRequest("CallVendorRequest", {
  vendorName: "creatora-companion",
  requestType: "StartRecord"
});
```

Use `StopRecord` to finish. Check `responseData.success` and `responseData.error`. Stop acknowledges the request while the dock finishes writing the file. A repeated start or stop never toggles the recorder. Check the dock for details on `start_failed`.

To use existing calls, load [source-recording.js](examples/source-recording.js) after defining `window.obsRequest`, then call `const restore = window.useCreatoraRecording()`. It routes only `StartRecord`, `StopRecord` and `CreateRecordChapter` through Companion on this page. Call `restore()` to undo it. Other clients and the native OBS Record button keep their normal behavior.

For simultaneous native and Companion recordings, enable **Follow OBS recording start/stop** in the Source Recording profile. This creates both recordings and is mutually exclusive with following streaming. An OBS stop only ends a Companion recording started by that follow option.

To mark the current moment from JavaScript, use your existing OBS WebSocket client while Source Recording is running. The built-in `CreateRecordChapter` request targets OBS's own recording. Companion registers the same request name under its vendor ID.

```js
const result = await window.obsRequest("CallVendorRequest", {
  vendorName: "creatora-companion",
  requestType: "CreateRecordChapter",
  requestData: { chapterName: action.Name_de }
});
```

For clients returning the OBS request result, check `result.responseData.created`. A false result includes `responseData.error` with `not_recording`, `paused`, `invalid_chapter_name` or `chapter_failed`. Omit `chapterName` for automatic naming or provide a string of up to 256 UTF-16 code units. The marker appears in the finished MP4 or MKV.

If your editor only imports the first video track, click **Split video files** in the dock and select a finished Companion MP4 or MKV. Splitting uses OBS's FFmpeg libraries automatically. The splitter copies each video and audio track without re-encoding into a new folder beside the original. Files use embedded track names, such as `OBS Program (VideoTrack 1).mp4` and `Microphone (AudioTrack 2).m4a`. Unnamed tracks keep numbered filenames. The original keeps its chapters. Import the files into your editor and line them up at the start of the timeline.

### Recording smoke test (Windows)

Add `--profile-defaults --sources-only` with `obs_x264` or `obs_nvenc_av1_tex` to check shared settings, a separate quality preset and two independent audio bitrates.

Build the optional `recording-smoke` target with the same SDK as the plugin. Run from the OBS 33 runtime's `bin/64bit` directory with that directory and Qt on PATH. Pass an absolute output folder and an encoder ID, for example `recording-smoke.exe D:\Recordings obs_x264`. For NVENC, place the matching OBS `obs-nvenc-test.exe` beside the test executable. Add `--pause` to test pause and resume at full frame rate. Verify the resulting file with `ffprobe -show_streams -show_chapters`. Expect three videos (Program, scene, red source), four silent AAC mixes, two isolated tones (440 and 880 Hz) and a Test marker chapter. The lower tone mutes at the marker. Use `--sources-only` to omit the four mixes. Add `--seven` or `--ten` to fill seven or ten slots with the test tones and verify the MP4 and MKV track names, counts and chapters.

Compare `--switch-scenes` with `--save-storage` to test a nested camera across scene changes and visibility toggles. With the legacy storage setting enabled, the camera should be black during the opening break, the hidden interval and the closing break. With `--mixed-storage`, the scene track should go black during breaks while the camera track stays red throughout. To test extraction, run `recording-smoke.exe --split <recording>`.

With FilmCraft installed, run `recording-smoke.exe --project <recording>` and check `filmcraft-cli --project <project.fcproj> inspect sequence`. Each video and audio row should have one clip with start and source-in at zero.
Use `--resolve` or `--capcut` for the individual exports, or `--all-projects` for all three. Check the track names, clip lengths and linked media against the split files.

## Multistream

Open **Docks → Creatora Multistream** in OBS. Drag the dock by its title bar to make it a separate floating window. Add one destination for each RTMP or RTMPS endpoint and choose whether it starts or stops with the main OBS stream. Each row has an enable checkbox and a Start/Stop button. Disabling a destination prevents future starts. Use Stop to end an output that is already running.

Recognized YouTube and Twitch destinations show a **↗** shortcut next to Start/Stop. It opens the platform's dashboard in your default browser using the account signed in there.

The editor lists all destinations on the left. Use **Add** or **Remove**, or select another destination to edit it in the same window. Edits stay in the window until you choose **Save**, and **Cancel** discards the whole draft. Stop a running destination before editing or removing it.

The editor offers separate destination, encoder, and output settings. Share OBS streaming or recording encoders, share a custom profile with another destination, or select an installed encoder and configure its settings. Custom profiles can select a scene, resolution, frame-rate divisor, audio mixer, and VOD track. If a shared OBS encoder is unavailable, start its corresponding OBS output first.

Each live destination displays its measured outgoing bitrate. For custom video profiles, use **Scene…** to switch scenes or follow OBS Program without restarting the output. Destinations sharing the same custom video encoder switch together. Destinations using the OBS streaming or recording encoder follow that encoder's feed. Live scene selections apply until the output stops.

Right-click empty space in the dock to add a destination or import and export all destinations. Right-click a destination to edit, remove, or export it by itself. These actions are also available under **Menu**. The bottom button starts all enabled destinations or stops all active outputs.

Imports append RTMP and RTMPS destinations, preserve shared encoder profiles, and require confirmation. Portable files contain stream keys and passwords in plain text. The Companion's saved settings remain encrypted for your Windows user.

## Why the original CMake command failed

`C:/path/to/obs-and-qt-sdk` was an example placeholder. `find_package(libobs)` requires OBS **development** headers, import libraries, and a `libobsConfig.cmake` package file. Installing OBS Studio alone is insufficient. OBS 33 additionally requires compatible `obs-frontend-api` and Qt 6 modules including **Qt6 WebSockets**. Do not copy random `libobs.dll` or Qt DLLs into your project.

## Obtaining the OBS 33 development SDK

**Recommended:** use [OBS's official plugin template](https://github.com/obsproject/obs-plugintemplate) and its Windows dependency/bootstrap process, or build the [OBS Studio 33 source](https://github.com/obsproject/obs-studio/releases) following the [official Windows build instructions](https://github.com/obsproject/obs-studio/wiki/Build-Instructions-for-Windows). Pin the OBS **33.x** release you intend to support; the plugin template's current default version may NOT be OBS 33. Supply the resulting *installed CMake development packages* as an SDK directory.

The SDK directory must actually contain both of these files (under any nested folder):

- `libobsConfig.cmake` (or `libobs-config.cmake`)
- `obs-frontend-apiConfig.cmake` (or `obs-frontend-api-config.cmake`)

It must also contain the corresponding header and binary/import libraries. Use matching Qt 6 development packages (Core, Widgets, Network and WebSockets). **Qt6WebSockets is not guaranteed to be included in the OBS plugin template's downloaded Qt package**; if missing, obtain a compatible Qt6 WebSockets development package. Do not mix incompatible Qt runtimes in the OBS installation.

## Build command (PowerShell)

Once the OBS 33 SDK has been built and installed at an actual path, run:

```powershell
.\scripts\build-windows.ps1 -ObsSdkRoot 'C:\actual\obs33-sdk' -QtRoot 'C:\actual\compatible-qt6'
```

You can omit `-QtRoot` if Qt is already found by CMake via your environment. If your installed Visual Studio uses another generator, pass `-Generator 'Visual Studio 17 2022'` (or another installed generator). A clean build is generated under `build-obs33`.

Alternatively configure directly:

```powershell
cmake -S . -B build-obs33 -A x64 -DOBS_SDK_ROOT='C:/actual/obs33-sdk' -DCMAKE_PREFIX_PATH='C:/actual/compatible-qt6'
cmake --build build-obs33 --config Release
```

The project will report missing development packages explicitly, and checks OBS major version when the SDK exports it. Successful CMake configuration is **not** proof of ABI compatibility: validate loading and functionality in a matching OBS Studio 33 build.

## Installation and operation

Once built, install `creatora-obs-companion.dll` in OBS's Windows x64 plugin directory using an OBS-compatible plugin layout. Launch OBS Studio 33, open **Docks → Creatora Companion**, and use **Settings → Connection** to set the HTTPS server. Pair through the Creatora account dashboard, then click **Connect**. The settings window also has separate **Allowed files** and **Stream automation** tabs.

By default the plugin connects **manually**. Enabling *Connect automatically when OBS starts* requires accepting a security warning. It uses outbound HTTPS/WSS only, Windows DPAPI for local credentials, short-lived tokens and a strict action allowlist. Disconnect immediately disables remote control; revoke the device in Creatora to invalidate server-side credentials.

Configure scene switching in **Settings → Stream automation** or in the Twitch dashboard under **Integrationen → NOALBS**. Add or remove levels and assign a scene to each bitrate threshold. During a stream, the companion switches to the highest threshold the selected source reaches for the configured number of readings. Below the lowest threshold, the companion keeps the current scene. Add a 0 kbps level if you want an offline scene.

Choose OBS output to monitor the outgoing stream, or choose Creatora MediaMTX, external MediaMTX, BELABOX Cloud, or a JSON endpoint to monitor an ingest source. The Creatora relay list comes from the paired account. Use the complete path statistics URL for external MediaMTX, the personal statistics URL for BELABOX Cloud, or a JSON endpoint with a numeric `bitrate` field in kbps. Approve an external URL in OBS before the companion polls it.

Save changes in either editor. The companion saves local drafts and syncs them with Creatora. If sync fails, the **Stream automation** tab shows a warning and a **Resync** button. If both copies changed, **Resync** lets you choose which settings to keep. OBS continues using the last applied settings until the new settings sync.

When OBS starts streaming, a paired Companion can ask Creatora to verify whether Twitch is live. The activity log identifies starts detected through Companion, Twitch EventSub, or periodic Twitch status checks.

The same dashboard has separate opt-ins to stop streaming after a confirmed outgoing Twitch raid and to close OBS normally after its streaming output stops. Grant **Stream beenden und OBS schließen** to the selected device to use either option. OBS stays open while recording, the replay buffer, or the virtual camera is active.

### Application launcher

Open **Settings → Applications** to add Windows executables to named loadouts. Select the programs to launch with OBS, start minimized, or close when OBS exits. You can manually start, restart, or close an application from the same tab. Use `--autostarter "Loadout name"` when starting OBS to select the startup loadout. If startup confirmation is enabled, this selection still asks for confirmation.

**Integrationen → OBS-Anwendungen** shows the active loadout on connected companions. Allow **Anwendungen anzeigen und steuern** on the paired device, enable **Remote control** for individual applications, and grant moderators the team permission **OBS-Anwendungen steuern**. Creatora receives the app’s display name, status, and an identifier. Executable paths stay local. Restart waits for the application to close normally before starting it again. The close-on-exit option applies to programs launched by this companion.

## Status

This is **source code, not a verified OBS 33 binary**. It was not compiled against OBS 33 here because the Windows OBS/Qt development toolchain is unavailable in this environment. Runtime compatibility, secure pairing, and command execution require integration testing with your actual Creatora server and OBS 33.


## Local builds for OBS 32 and OBS 33

Build against a separately prepared OBS source/development tree for the target release.
Each target uses a separate CMake build directory and ZIP name.

```powershell
.\scripts\build-obs32.ps1 -ObsRoot 'C:\OBS-Development\obs-studio-32' -Clean
.\scripts\build-obs33.ps1 -ObsRoot 'C:\OBS-Development\obs-studio-33' -Clean
```

The scripts use `Creatora-org/creatora-obs-companion` as the release repository and
derive the plugin version from the most recent reachable `vYY.MM.V`
Git tag. Run `git fetch --tags` after cloning if needed, or pass
`-Version '26.12.1'` and `-GitHubRepository 'owner/repo'` explicitly.
If no tag is available, the version falls back to `0.0.0` with a warning.

To build using the existing OBS 33 script for OBS 32 directly, pass
`-ObsMajor 32`. The OBS development tree must match the selected major.
CI publishes separate OBS 32 and OBS 33 Windows archives.

## OBS 32.1.x compatibility

The Windows CI builds **separate OBS 32.1.2 (Qt 6.8.3)** and
**OBS 32.2.2 (Qt 6.11.1)** binaries, each compiled against the matching
OBS source and Qt runtime. Use the ZIP matching your installed OBS version;
these builds are not interchangeable. OBS logs now print compiled/runtime Qt versions and an
explicit reason when the plugin's dock initialization fails.

If OBS prints only `Module '../../obs-plugins/64bit/creatora-obs-companion.dll' not loaded`,
check dependencies using `dumpbin /dependents creatora-obs-companion.dll`
from a Visual Studio developer command prompt. Windows may be unable to find
Qt6WebSockets or a required Qt entry point, and an OBS module-load failure alone
does not identify the exact error.

## Windows ZIP layouts

The local build scripts, standalone OBS 33 packager, and CI release packager
produce the same three-DLL layouts. ZIPs have no extra root folder, install
file, or nested bin directory. The TLS plugin is under each plugin's `tls/`
subdirectory, not next to Qt6Network.dll.

OBS 33:
```text
plugins/
└── creatora-obs-companion/
    ├── creatora-obs-companion.dll
    ├── Qt6WebSockets.dll
    └── tls/
        └── qschannelbackend.dll
```

OBS 32:
```text
obs-plugins/
└── 64bit/
    ├── creatora-obs-companion.dll
    ├── Qt6WebSockets.dll
    └── tls/
        └── qschannelbackend.dll
```

### OBS-specific release archives

GitHub Actions now produces three distinct Windows archives for each version tag:

- `creatora-obs-companion-vVERSION-obs32.1-win64.zip` (built against OBS 32.1.2, Qt 6.8.3)
- `creatora-obs-companion-vVERSION-obs32.2-win64.zip` (built against OBS 32.2.2, Qt 6.11.1)
- `creatora-obs-companion-vVERSION-obs33.0-win64.zip` (built against OBS 33.0.1, Qt 6.11.1)

The archive's **internal folder layout** remains `obs-plugins/64bit` for both
OBS 32 versions and `plugins/creatora-obs-companion` for OBS 33. Each contains
the companion DLL, Qt WebSockets DLL, and Windows Schannel TLS backend DLL.
The build verifies Qt WebSockets and Schannel major/minor versions against
Qt6Core.dll from the matching official OBS runtime. The updater prefers an exact
OBS beta or RC package when present in the selected Companion release. Otherwise
it shows the stable fallback and warns that preview compatibility is unverified.
The experimental releases setting controls the Companion release channel separately.

## OBS-managed companion settings and portable installations

Creatora stores its local configuration through OBS's module configuration path
(`obs_module_config_path("settings.ini")`), rather than writing to the global
Windows registry using Qt's organization/application settings.

- Normal OBS: inside OBS's per-user `obs-studio/plugin_config/creatora-obs-companion/` folder.
- Portable OBS: inside that portable OBS installation's own `config/obs-studio/plugin_config/creatora-obs-companion/` folder.
- Configuration includes server URL, auto-connect preference, allowed-file list,
  and Windows DPAPI-encrypted credentials. Independent portable OBS installations
  no longer share a global configuration.

**Upgrading from older Creatora builds:** If the OBS-specific `settings.ini`
is missing or empty on startup, the companion imports the existing legacy
global `Creatora/CreatoraObsCompanion` settings **once** into that OBS
installation. This includes server URL, auto-connect preference, allowed files,
and the encrypted pairing credentials. If local settings already exist, they
are never overwritten by the global settings. Existing global settings are left
untouched, and the migration logs success without logging any secrets.

**Portable-installation note:** Each new portable OBS installation with no
local configuration will import the same legacy global settings if they exist.
This includes the previous device pairing, so unpair/re-pair if you want unique
device credentials per portable OBS instance. Windows DPAPI encryption is still
bound to the Windows user: after moving a portable folder to another Windows
account or machine, existing credentials may not decrypt and re-pairing will
be necessary.

## OBS major-version compatibility

OBS 32.1.2 uses Qt 6.8.3, whereas OBS 32.2.2 uses Qt 6.11.1. Qt aims for
binary forward compatibility from older to newer Qt 6 runtimes; this does not
guarantee OBS module ABI compatibility or that a bundled Qt6WebSockets DLL
will load in a newer OBS runtime. The known v0.1.8 binary failed to load
under OBS 32.2.2, so the CI retains **separate OBS 32.1.2 and 32.2.2
artifacts** until a single OBS 32 DLL pair is tested successfully on both.
OBS 33 uses its own artifact. Do not rename an unverified OBS 32.1 binary
as a universal OBS 32 release.

## HTTPS/TLS support on Windows

Qt 6 loads its TLS implementation as a plugin. Windows packages now include
`tls/qschannelbackend.dll` from the exact matching Qt installation; it uses
the native Windows Schannel TLS implementation, not a separately supplied
OpenSSL library. Qt searches the plugin installation path because
`plugin.cpp` adds the Creatora binary directory via
`QApplication::addLibraryPath()` before initializing the companion.

This fixes the packaging omission behind `TLS backend unavailable` in clean
portable OBS 32.2.2 installations. Do not copy a TLS plugin from a different
Qt minor version or place it directly in `bin/64bit`; keep it in the packaged
`tls/` directory. A successful build must still be tested in portable OBS.
