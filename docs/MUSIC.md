# Music

Lumen plays albums ripped to the hard drive or a USB drive, while you browse: the music plays on whichever page is
open, and stops when a game starts. Music CDs and a visualizer are next (docs/ROADMAP.md, milestone 6).

## Albums

An album is a folder of music files: MP3, FLAC, Ogg Vorbis or WAV. Lumen looks for them in the music folders,
`hdd:\Music`, `usb0:\Music` and `usb1:\Music` unless `lumen.ini` has `music = <folder>` lines, and in folders in those,
three deep:

```
hdd:\Music\
    Artist\Album\01 - Track.mp3         the artist from the folder above the album's
    Artist - Album\01. Track.flac       or from the album's own name, before " - "
    Artist\Album\Disc 1\01 Track.ogg    a disc is an album of its own
```

Tracks play in their files' name order, and show as their names without the track number in front or the extension.
Files that aren't music (cover art, playlists) are left out.

The console's own dashboard rips CDs to WMA, inside its content store, which Lumen doesn't read: rip to MP3, FLAC or
OGG on a PC and copy the folders over (by FTP, or on a USB drive).

## Playing

**Back** on the games, or Settings > **Music**, lists the albums, by artist; an album's page has **Play**, **Shuffle**,
and its tracks, each playing the album from there. **Now Playing** shows the track, how far it's got, the album and the track number:

| Button | |
| --- | --- |
| A | pause, or play again |
| LB, RB | the track before (or this one's start, after its first three seconds), the next |
| Left, Right | back or on ten seconds |
| X | shuffle the tracks after this one, or put them back in order |
| Y | stop |
| B | back: the music plays on, and the Music page shows it at its top |

## How it's built

| Part | Where |
| --- | --- |
| The albums and the pages | `src/core/lm_music.c` |
| The player: a thread decoding the tracks in turn, made stereo at 48 kHz | `src/core/lm_player.c` |
| The decoders: dr_mp3, dr_flac, dr_wav (`third_party/dr_libs`) and stb_vorbis (`third_party/stb`), public domain | `src/core/lm_decoder.c` |
| The sound: xsdk's audio on the console, SDL's in lumen_sdl, a file in lumen_host | `lm_audio_*` in `src/xbox/platform.c`, `src/host/` |

The player decodes about 23 ms at a time and hands it to the sound, which holds about 43 ms on the console, so a pause
or a skip is heard at once and the dashboard's frames never wait on it. On the console the music goes to the front
left and right speakers.

lumen_host has no sound: it keeps the time the sound would take, and writes it to the file `LUMEN_AUDIO_OUT` names,
as 48 kHz stereo 32-bit floats, which the tests check (tests/run_host.sh, "Music").
