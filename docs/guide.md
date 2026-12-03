# Using Murmur

This is what each screen does and which buttons do it, written from the code (`src/app/*.c`), not from a console. Murmur has not been run on a Wii U yet, so if a button here does something else on yours, [open an issue](https://github.com/ewanc26/murmur/issues).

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

The first time Murmur starts without a seed file it asks you to scribble on the GamePad until a bar fills. That makes the random seed Murmur needs to go online. The seed stays on this console and is never shared with another. When the bar is full Murmur saves it and asks you to quit and start it again. B skips this, and Murmur then stays offline.

## Home

Spaces, Sign in (or Sign out), TV display, Diagnostics and Quit. Spaces needs you signed in.

TV display switches between TV plus GamePad and Off-TV Play, where the TV goes idle and everything happens on the GamePad. Sign out asks first, then forgets the session and everything Murmur cached from Colibri.

## Signing in

There are two ways:

- **App password.** Fill in the server (`https://bsky.social` unless your account lives elsewhere), your handle and an app password, then choose Sign in. Not your account password.
- **OAuth, through a node.** Put the URL of a Wolfram OAuth node in the server field, your handle in the next, and leave the app password empty. Murmur shows a link and a code; open the link on a phone or computer, sign in there, and Murmur carries on by itself. Colibri may not accept a node session yet; the README says why.

Once you are in, Murmur opens your Spaces.

## Spaces

The Colibri Spaces you belong to. A opens one; + refreshes. A Space Colibri says is unavailable is shown dimmed and does not open.

Whatever Murmur saw last time is shown straight away while it asks Colibri again, so the list can change under you a moment after it appears.

## Channels

The Space's channels, each with its topic. A opens a text channel; + refreshes. Voice channels are listed, dimmed, and do not open: Murmur has no voice.

## A channel

The channel's recent messages, newest at the bottom. Each one shows who wrote it, their handle and how long ago. Your own messages are drawn slightly lighter, so you can find them. A message that carries an attachment, a forward or a link preview says so instead of showing it.

- **Up/Down**, or dragging, moves back through the messages Murmur holds and forward again.
- **A** opens the keyboard on your message. Ret makes a new line. Cancel or OK closes the keyboard and keeps what you typed.
- **Y** sends it. If the send fails, the message stays so you can try again.
- **+** refreshes.

Only the most recent messages are held; Murmur does not page further back in 0.1.

## Diagnostics

Paths, network state, library versions, the trust store, Wolfram, whether sign-in is available (a missing entropy seed shows here), the network worker, the Colibri AppView Murmur asks, and the session. If something will not connect, this is the screen to look at, and the one to photograph for an issue.
