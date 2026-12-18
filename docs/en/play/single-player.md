# Local single-player

[简体中文](../../play/single-player.md) / English

Prepare your Windows environment and version-matched original archive before starting. [Getting started](../getting-started.md)

## Register and start a match

1. Run `.\Start-CSO2012.cmd` from the repository root. In the launcher, select **账号注册** (Register) and create an account for this server. Usernames are 4 to 16 ASCII letters, digits, or underscores and are case-insensitive. Passwords are 8 to 32 visible ASCII characters with no spaces. Use a separate password for each server. [Launcher entry point](../../../Start-CSO2012.cmd)
2. Click **开始游戏** (Start Game) and sign in with the account you just created. In the **巨树** room for Tree of Life (生命之树), `P1` in the room roster identifies your character.
3. Click **开始游戏** (Start Game) on the right side of the room window. The default is nine bots at difficulty 7. Each time the room window opens, you have 35 seconds, including loading time. To change the bot count, click the chat box, enter `/bot 4`, and press Enter. Look for the confirmation in chat. `/bot 0` turns off bots. A solo match needs at least one bot and supports up to 11.
4. Click the map view to take control. Use WASD to move, the mouse to look, Space to jump, Ctrl to crouch, the left mouse button to attack, and R to reload. If infected, you can use the original zombie claws. Press Esc to release the mouse and press it again to leave the match.
5. Finishing or leaving a match returns you to the same room with your character and bot settings. Registered players who complete all 13 rounds can earn 100 coins, 60 XP, one Password Box (密码箱), and one Standard Decoder Chip (普通破译芯片). Check the room's title bar for the result. Guest players and players who leave early earn zero rewards.

## Shop, inventory, and loadout

In the waiting room, choose **商店** (Shop) or **我的信息** (My Info) at the top. Each original screen stays open for up to 35 seconds. Press Esc to return to the room.

- Click **购买** (Buy) on an item to see its rental duration, price, and your balance. The final confirmation submits the purchase. Renewing an active rental adds time to its remaining duration. If the window closes after confirmation, reopen your inventory to check the item and your balance.
- **我的信息** (My Info) shows your inventory and rental expirations. The Desert Eagle (沙鹰, `DesertEagle`) currently costs 50 coins for three days. Click **装备** (Equip) on its card, check the secondary weapon slot on the left, and return to the room to start a match. Click **装备** (Equip) on the USP45 card to switch back. When the rental expires, the next match uses the permanent USP. A match already in progress uses the loadout selected at its start.
- In **我的信息** (My Info), select **密码箱** (Password Box), select a usable **普通破译芯片** (Standard Decoder Chip), then click the green box to confirm or **关闭** (Close) to cancel. Opening a box consumes one box and one chip and permanently adds the prize to your inventory. Duplicate permanent prizes leave one copy in your inventory.

The current match loadout supports the permanent USP and a Desert Eagle with an active rental. Your persistent account also works with the two-player account server in the same deployment directory. [Shop and reward rules](../../../packages/master-server/src/rules.ts) · [Two-player account server](multiplayer.md#standalone-server)

## Guest trials

| Entry point | What to do |
| --- | --- |
| **临时访客** (Temporary Guest) in the sign-in window, or `.\Start-CSO2012.cmd -play` | Double-click **怀旧服** (Classic Server), **自由频道 2** (Free Channel 2), and **巨树** (Tree of Life room) in order. Click **准备完毕** (Ready) to take over as host, then click **开始游戏** (Start Game). |
| `.\Start-CSO2012.cmd -host` | Create a room directly with a temporary character. Start the match on the right side of the room window. |
| `.\Start-CSO2012.cmd -lobby` | Browse the server, channels, and rooms, then try readying up and canceling. |
| `.\Start-CSO2012.cmd -view` | Take control of a temporary character in the Tree of Life trial. The session ends at the first round reset. |

Guest accounts and rooms are cleared when the temporary service ends.
