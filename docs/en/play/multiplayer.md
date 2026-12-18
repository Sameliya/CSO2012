# Two-player matches

[简体中文](../../play/multiplayer.md) / English

Two players and one bot play 13 rounds on Tree of Life (生命之树). If one player leaves, the other can continue with their own character and seat.

## Two windows on one PC

Run `.\Start-CSO2012.cmd -duo` from the repository root. Both windows load the same map. The temporary characters earn zero rewards. Click the game view to take control, and press Esc to release the mouse before switching windows. The second seat has an XInput controller path. Physical controllers still need testing.

## Standalone server

| Mode | Host command | Player entry point |
| --- | --- | --- |
| Persistent accounts with match rewards | `.\Start-Server.cmd -battle-account` | A matching `Join-CSO2012.exe` and a `CSA1-` invitation |
| Temporary guests with no sign-in | `.\Start-Server.cmd -battle` | `Join-CSO2012.exe` or `.\Start-CSO2012.cmd -join` from a prepared source checkout, with a `CSO1-` invitation |

1. For portable play, each player extracts the matching player package to a writable local folder. It requires Windows 10 or 11 x64, .NET Framework 4.8, and about 2 GB of free space. On your first run of `Join-CSO2012.exe`, click **选择原包** (Select Original Archive), choose your legally obtained, version-matched `cso2012.zip`, and wait for verification. You can stop the process with **取消准备** (Cancel Preparation). [Build the player package](../maintainers/packaging.md)
2. Before starting the account server, close any local launcher or master service that is using the database in the same directory. Run the host command as a standard Windows user from the repository root or, for a portable account server, from its extracted directory. Send each player their own invitation privately. Each invitation works once and expires three minutes after it is generated.
3. Paste the full invitation into **本场邀请** (Match Invitation) and click **加入对局** (Join Match). If you use the guest command `.\Start-CSO2012.cmd -join`, paste the invitation at the terminal prompt and press Enter. Guest players enter the map when both seats are connected. When both account seats connect, a separate three-minute window begins for registration, sign-in, and readying up.
4. On the account server, sign in with your account for that server. To register a new account, click **创建账号** (Create Account). Re-enter the password after registration and sign in. [Username and password rules](single-player.md#register-and-start-a-match)
5. After you sign in, the preparation window shows coins, XP, boxes, and chips. You can open **商店** (Shop) or **我的信息** (My Info) for up to 35 seconds per visit. Equip an active Desert Eagle rental or the permanent USP in your inventory, then press Esc to return to the preparation window. Both players must click **准备** (Ready) to enter the map. To leave while waiting, click **退出本场** (Leave Match).

Click the map view to take control. Use WASD to move, the mouse to look, Space to jump, Ctrl to crouch, the left mouse button to attack, and R to reload. Press Esc to release the mouse and press it again to leave the match.

Eligible account players who complete all 13 rounds can earn 100 coins, 60 XP, one Password Box (密码箱), and one Standard Decoder Chip (普通破译芯片) per seat. Guests and players who leave early earn zero rewards. Check the server receipt in the join window after the match. If a transaction or reward response was interrupted, sign in with a fresh invitation to check your balance and inventory. To host another match, wait for the server to end the current one, then rerun the host command for fresh invitations.

## Private LAN

By default, the server binds to `127.0.0.1` and lets Windows assign the port. To configure a private LAN, copy `server.config.example.toml` to `server.config.toml`. Under `[battle]`, use the private IPv4 address of the host's network adapter and an available TCP port. Use `0` to have Windows assign a port. [Configuration example](../../../server.config.example.toml)

```toml
[battle]
host = "192.168.1.20"
port = 27015
```

The invitation carries the connection address and the server certificate fingerprint. The joiner verifies the fingerprint during the TLS connection. Use invitations shared privately by a host you trust. The two-player server has been tested over TLS loopback on a single Windows machine. LAN play across two physical devices still needs validation. [Validated scope](../testing.md#validated-scope)
