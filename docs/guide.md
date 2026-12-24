# Using Murmur

This is what each screen does and which buttons do it, written from the code (`src/app/*.c`), not from a console. Murmur has not been run on a Wii U yet, so if a button here does something else on yours, [open an issue](https://github.com/ewanc26/murmur/issues).

The pictures are mockups. They are drawn on a PC by Murmur's own drawing code from invented Spaces, channels and people (`make -C tests mockup`, then `python3 tools/make-mockups.py`). They show what the code draws; they are not captures from a console, and nothing in them came from Colibri.

With both screens on, they divide the work. The TV shows the channel in full, and the GamePad is the remote: the same lists, a line each, with the keyboard on the pad. While you are typing, the TV shows the message you are writing. Off-TV Play gives the GamePad the whole interface on its own.

## Buttons

| Button | Does |
|---|---|
| D-pad, either stick | Move. Up and Down go through lists; in a channel they go back and forward through the messages. |
| A | Open the highlighted thing. In a channel, write a message. |
| B | Back. On the keyboard B types a backspace instead; leave with the keyboard's Cancel key. |
| Y | In a channel, send the message you wrote. |
| + | Refresh what you are looking at. |
| GamePad touch | Tap what you would press. Rows, the Back pill in the corner and the footer prompts are all tappable. Drag a finger up or down a list, or a channel, to scroll it; a drag never also counts as a tap. |

HOME never reaches Murmur: Aroma keeps it. Leave with Quit on the home screen.

The footer names the buttons that work on the current screen. A prompt that names one button ("A: open") is a button you can tap on the GamePad; one that names a range ("Up/Down: older") is only a hint.

## First run

![First run, on the GamePad](mockups/first-run-drc.png)

The first time Murmur starts without a seed file it asks you to scribble on the GamePad until a bar fills. That makes the random seed Murmur needs to go online. The seed stays on this console and is never shared with another. When the bar is full Murmur saves it and asks you to quit and start it again. B skips this, and Murmur then stays offline.

## Home

![Home on the TV](mockups/home-tv.png)

Spaces is the large tile on the left, with the account you are signed in as. Beside it are Sign in (or Sign out), TV display, Diagnostics and Quit. The D-pad moves to the tile that is actually in that direction. Spaces needs you signed in.

TV display switches between TV plus GamePad and Off-TV Play, where the TV goes idle and everything happens on the GamePad. Sign out asks first, then forgets the session and everything Murmur cached from Colibri.

## Signing in

![Signing in, on the GamePad](mockups/sign-in-drc.png)

Each Wii U user on the console has their own sign-in (the README says where it is kept).

There are two ways:

- **App password (legacy).** Fill in the server (`https://bsky.social` unless your account lives elsewhere), your handle and an app password, then choose Sign in. Not your account password.
- **OAuth, through a node.** Put the URL of a Wolfram OAuth node in the server field, your handle in the next, and leave the app password empty. Murmur shows a link and a code; open the link on a phone or computer, sign in there, and Murmur carries on by itself. While it waits, the screen shows only the link and the code, large enough to read from across the room. Colibri may not accept a node session yet; the README says why.

![Waiting for a pairing](mockups/pairing-tv.png)

### Scanning a code (not switched on yet)

A build with OAuth support adds a third way: leave the server field and the app password empty, enter your handle and choose Sign in. Murmur shows a QR code on both screens. Scan it, approve on your phone, and check that the phone shows the same code as the console. Press **A** to type the code your phone gives you instead, or **B** to cancel. No released build does this yet.

![Waiting for approval on a phone](mockups/qr-sign-in-tv.png)

Once you are in, Murmur opens your Spaces.

## Spaces

![Spaces on the TV](mockups/spaces-tv.png)

The Colibri Spaces you belong to. A opens one; + refreshes. A Space Colibri says is unavailable is shown dimmed and does not open.

Whatever Murmur saw last time is shown straight away while it asks Colibri again, so the list can change under you a moment after it appears.

If you belong to no Spaces yet, the screen says so and offers only +, to look again after you have joined one in Colibri.

![No Spaces yet, on the GamePad](mockups/spaces-empty-drc.png)

## Channels

![Channels, on the GamePad](mockups/channels-drc.png)

The Space's channels, each with its topic, under the Space's categories in the order Colibri shows them. Channels in no category come first. A opens a text channel; + refreshes. Voice channels are listed, dimmed, and do not open: Murmur has no voice.

A channel with unread messages has a white dot at its right edge. A number in a white chip means that many unread messages mention you. Opening a channel does not mark it read. A message counts as read once it has been the newest one on the TV for two seconds, with no menu or picture viewer over it; Murmur then tells Colibri you have read up to that message, and nothing newer. In Off-TV Play the TV shows no messages, so nothing is marked. The dot also clears when you read the channel elsewhere, such as on the web. Murmur shows what it last saved until the next refresh replaces it.

![Channels, on the TV, with unread markers](mockups/channels-tv.png)

If Colibri cannot send the categories, the channels are listed without them rather than not at all.

## A channel

![A channel on the TV](mockups/channel-tv.png)

The channel's recent messages, newest at the bottom. Each one shows who wrote it, their handle and how long ago. Your own messages have a pale bar down their left edge, so you can find them.

Messages from one person a few minutes apart are drawn as one run, with their name only on the first, as Colibri shows them. Where the day changes, a line says which day the messages below it are from (Today, Yesterday, or the date, in UTC).

![Older messages: a run, and a day divider](mockups/channel-scrolled-tv.png)

Pictures appear under the text, laid out as Colibri lays them out: one at its own shape, several in rows. A GIF shows its first frame, marked GIF. A spoiler stays covered until you open it.

![Pictures in a channel](mockups/channel-media-tv.png)

Files Murmur cannot show, such as a video, a recording or a document, appear as a line with their name and size. A link preview shows the site, the title and its picture. A forwarded message says which channel it came from.

![Files and a link preview](mockups/channel-files-tv.png)

![A forwarded message](mockups/channel-forward-tv.png)

A message too tall to fit at the top of the screen, and every message on the GamePad while it is a remote for the TV, says what it carries in one line instead ("2 pictures, 1 file").

When you open a channel, Murmur first shows what it saved last time. Pictures wait for the fresh messages before they load, because the links Colibri gives for them only work for about an hour.

- **X**, or tapping a picture on the GamePad, opens the pictures of the lowest message on screen that has some, as large as the screen allows, with the author's description under them. **Left/Right** moves between them; **B**, **A** or a tap closes the viewer.

![A picture in the viewer](mockups/viewer-tv.png)

- **Up/Down**, or dragging, moves back through the messages Murmur holds and forward again.
![Writing a message: the keys on the GamePad](mockups/compose-drc.png)

- **A** opens the keyboard on your message. Ret makes a new line. Cancel or OK closes the keyboard and keeps what you typed.
- **Y** sends it. If the send fails, the message stays so you can try again.
- **+** refreshes.

When a request fails, the reason appears in a strip just above the button prompts, and the messages move up to make room for it rather than going underneath.

![A send that failed](mockups/channel-error-tv.png)

With both screens on, the GamePad shows each message as one line, as a remote for the TV. In Off-TV Play it shows them in full:

![A channel in Off-TV Play](mockups/offtv-channel-drc.png)

Only the most recent messages are held; Murmur does not page further back in 0.1.

## Diagnostics

![Diagnostics on the GamePad](mockups/diagnostics-drc.png)

Paths, which of Murmur's user folders is in use, network state, library versions, the trust store, Wolfram, whether sign-in is available (a missing entropy seed shows here), the network worker, the Colibri AppView Murmur asks, the session, and memory in use, one per row. Anything that would stop Murmur working is shown in red. If something will not connect, this is the screen to look at, and the one to photograph for an issue.

Memory shows what is in use and free, the size of one block sure to fit, and the most seen in use. The log records the same at start-up, once a minute and at shutdown, so after a long scroll open this screen or read the log.
