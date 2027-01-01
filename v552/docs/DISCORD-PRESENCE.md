# Discord Rich Presence

This local Windows integration shows that Splatoon 2 is running and the elapsed session time in Discord desktop. Startup is labeled separately until the first rendered presentation. It does not infer menus, stages or matches from file reads.

The feature defaults to Off. In RecompLauncher, choose **General → Discord Rich Presence → On** and restart the game. Discord desktop must be running and its activity sharing must permit game activity.

## Application configuration

The project uses public Application ID **1581938934848421910**, supplied by the maintainer. Turning the feature On uses this ID automatically. Invalid overrides disable presence and write a short diagnostic without preventing gameplay.

Manage the project application at the [Discord Developer Portal](https://discord.com/developers/applications). Discord uses its configured application name for the game name shown on profiles. No bot token, client secret, OAuth login or user token is needed for this presence-only integration.

For a different local application, set NX_DISCORD_CLIENT_ID to its numeric ID before starting RecompLauncher. The helper explicitly forwards it. Alternatively pass --discord-client-id=<public-id> to the helper. The built-in project ID is defined in discord_presence_protocol.h.

Direct runtime testing uses NX_DISCORD_PRESENCE=1 together with NX_DISCORD_CLIENT_ID. The helper's saved Off setting takes precedence over an inherited enabled environment value. The existing source build discovers the new runtime translation unit automatically.

## Behavior and limits

- The connection uses local Windows named pipes. All connection, response handling and retries happen on a dedicated worker.
- Presence sends only a fixed activity description, startup/running state, process ID and session timestamp. It does not include file paths, account names, saves, console keys or LAN peer addresses.
- State changes are rate-limited. Reconnection preserves the original session timestamp. Invalid application IDs and missing Discord do not prevent gameplay.
- Normal exit attempts to clear the activity, closes the connection and bounds the wait for the worker. Discord owns final display and removal timing.
- No join or spectate invitations, party information, stage names or artwork are configured.
- Shader-only preparation does not start presence. The toggle does not alter shader compatibility.
- Linux, macOS and other non-Windows builds use no-op hooks.
- The local simulator tests framing, handshake, fragmented reads, ping/pong, activity payloads, clearing, disconnect and error cases. The local v1.0.7 native executable and helper have been rebuilt. Native resource reuse and 96 GPU alpha-test cases passed with Vulkan validation; all 200 helper startup checks passed. A real Discord profile and gameplay with the integrated build remain unverified.

Protocol references are [Discord RPC](https://github.com/discord/discord-api-docs/blob/main/developers/topics/rpc.mdx) and [Rich Presence without authentication](https://github.com/discord/discord-api-docs/blob/main/developers/discord-social-sdk/development-guides/setting-rich-presence.mdx).

Run **python v552/tools/tests/windows/test-discord-presence.py** from the repository root on Windows with the project's WSL LLVM-MinGW compiler available. This runs only a local simulated pipe, without launching the game or connecting to a Discord account.
