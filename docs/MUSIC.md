# Music

Lumen plays albums ripped to the hard drive or a USB drive, and music CDs, while you browse: the music plays on
whichever page is open, and stops when a game starts. Now Playing shows it with a visualizer of Lumen's own.

## Albums

An album is a folder of music files: MP3, FLAC, Ogg Vorbis or WAV. Lumen looks for them in the music folders,
`hdd:\Music`, `usb0:\Music` and `usb1:\Music` (on the original Xbox `E:\Music`, `F:\Music` and `G:\Music`) unless `lumen.ini` has `music = <folder>` lines, and in folders in those,
three deep:

```
hdd:\Music\
    Artist\Album\01 - Track.mp3         the artist from the folder above the album's
    Artist - Album\01. Track.flac       or from the album's own name, before " - "
    Artist\Album\Disc 1\01 Track.ogg    a disc is an album of its own
```

Tracks play in their files' name order, and show as their names without the track number in front or the extension.
Files that aren't music (cover art, playlists) are left out.

The music folders are chosen on screen too: **Music folders**, last on the Music page, lists them with how many albums
each has; **Add folders...** opens the folder browser (as Menu > Games > Game folders does), and A on a folder has a menu
to open it in Files or stop looking in it.
`lumen.ini`'s `music =` lines are written again, and the albums looked for again at once.

### Tags

What a track's tags say is used over its file's name: ID3v2 (2.2, 2.3 and 2.4) and ID3v1 in an MP3, Vorbis comments
in a FLAC or an Ogg Vorbis file (`src/core/lm_tags.c`). WAV files have none read.

- An album is named by its first track's album tag, and its artist by the album artist (`TPE2`, `ALBUMARTIST`), else
  the track's artist; the folder names it when there are none. A disc's folder (`Disc 1`, `CD2`) is "<album> (disc 1)".
- As its page opens, every track's tags are read: tracks show their titles, play in their track numbers' order when
  every one has a number (discs first), and a track by another artist than the album's says so beside it, as on a
  compilation.

Only the tags are read, a few KB a file, never the music, and nothing is kept: the albums' list reads each album's
first track's as it's made, and an album's page its tracks'. Plugins read a file's tags with `lumen.tags(path)`
(docs/PLUGINS.md).

### Album art

An album's picture shows beside its row in Music, and beside its tracks on its page: a `cover`, `folder`, `front`,
`album` or `albumart` `.jpg` or `.png` in its folder (in that order, any case), or else the picture in its tracks' tags
(ID3's `APIC`, FLAC's `PICTURE`; the front cover when there are several). A picture in tags is copied out, as it is,
to `cache\music\` as the album's page first opens, and shows beside its row from then on. Pictures are made smaller
(400 by 400 at most) on the picture cache's thread, once, into `cache\pictures\` (src/ui/ui_covers.h), so a large one
doesn't hold up the page; both folders can be deleted, and are made again.

The console's own dashboard rips CDs to WMA, inside its content store, which Lumen doesn't read: rip to MP3, FLAC or
OGG on a PC and copy the folders over (by FTP, or on a USB drive).

## Music CDs

A music CD in the drive is told ("Music CD: 12 tracks, in Music") and shows first in the games, as a game disc does
(amber, in every view; as covers, a picture of a CD, `ui/images/music-cd.png`, which `tools/make_music_cd.py` draws),
and first in Music: A on either opens it as an album of its tracks, with their lengths. It plays as any album does,
read from the disc as it plays; taken out, the music stops. A CD with music tracks besides its data plays its music
tracks. System's Disc drive row says it's there.

Lumen reads the disc's table of contents and its audio sectors through the kernel's CD-ROM requests on
`\Device\Cdrom0` (`lm_cd_tracks` and `lm_cd_read`, `src/xbox/platform.c`), numbered and laid out as Windows' CD-ROM
interface has them, which the console's kernel is taken to share. That's untried on a console (docs/CONSOLE.md,
step 17).

### Names and covers

As a CD goes in, the bundled cdinfo plugin looks it up on [MusicBrainz](https://musicbrainz.org) by its disc ID, a
fingerprint of its table of contents (`src/core/lm_cd.c`; https://musicbrainz.org/doc/Disc_ID_Calculation), and
gets its album, artist, year and track titles: the games show the album and artist ("Scribbling in the Sand",
"Michael Card · Music CD · 17 tracks"), and its page and Now Playing its tracks' titles. Its cover comes from the
[Cover Art Archive](https://coverartarchive.org), the release's own or, when it has none, its release group's (any
edition of the album), into `covers\cd-<disc ID>.jpg`, which the games show in place of the picture of a CD.

What it finds is kept in `lumen.db` (its `cds` table), so a CD is looked up once and named at once, offline, ever
after. A disc MusicBrainz doesn't know is matched by its table of contents to a close one, or found as a CD stub
(album, artist and titles someone entered); one neither knows stays "Music CD", its tracks by number. MusicBrainz's data
is CC0; the plugin asks it at most once a second, as it asks, naming itself in its User-Agent. Nothing's fetched while
Settings' "Covers and names online" is No.

lumen_sdl plays the PC's own drive's music CDs (Linux's CD-ROM requests on `/dev/sr0`, or the device
`$LUMEN_CD_DEVICE` names). lumen_host never reads the drive, so the tests don't see what's in it. On a PC, `$LUMEN_CD`
names a folder holding an image of a CD instead: `image.bin`, its sectors from the first, 2352 bytes each,
and `toc.txt`, a line per track, `<number> audio|data <first sector> <sectors>`; `$LUMEN_DISC` has to name a folder too,
for the drive. The tests make one (tests/run_host.sh, "Music CDs").

## Playing

**Back** on the games, or Menu > **Music**, lists the albums, by artist; an album's page has **Play**, **Shuffle**,
and its tracks, each playing the album from there. **Now Playing** shows the visualizer, and over it the track, how far it's got, the album,
the track number and the visualizer's preset:

| Button | |
| --- | --- |
| A | pause, or play again |
| LB, RB | the track before (or this one's start, after its first three seconds), the next |
| Left, Right | back or on ten seconds |
| Up, Down | the visualizer's preset before, or the next |
| X | shuffle the tracks after this one, or put them back in order |
| Y | stop |
| B | back: the music plays on, and the Music page shows it at its top |

## Visualizer

Lumen's own, after Milkdrop's way of working rather than its code: each frame is the last one warped and faded, with
the sound drawn over it, so what's drawn leaves trails that the music pushes about. The warp zooms, turns and ripples
the picture through a 32 by 18 mesh, as Milkdrop's does, and the bass zooms it further each beat (against how loud the
bass has been lately, so quiet music moves it too). Five presets:

| Preset | |
| --- | --- |
| Tunnel | a ring that the waveform bends, falling away into a turning tunnel |
| Ripple | the waveform across, rippling outward |
| Bloom | dots round a ring, blooming out and turning |
| Kaleidoscope | the waveform, its trails mirrored left to right |
| Spectrum | the spectrum, bass in the middle, mirrored out to the treble, drifting into the middle |

It's drawn in software at 256 by 144 and stretched over the page, so it looks the same on the console, in lumen_sdl and
in the tests; it takes under a millisecond a frame on a PC, and the console run (docs/CONSOLE.md, step 16) is to say
what it takes there. It draws only while Now Playing is the top page.

projectM, the open-source Milkdrop, can't run on the console: it draws only through OpenGL, and compiles each preset's
shaders as it loads them, where xsdk builds shaders with the title. It could run in lumen_sdl, as a native plugin
(docs/PLUGINS.md), which its licence, the LGPL 2.1, allows as a library loaded apart from Lumen.

## How it's built

| Part | Where |
| --- | --- |
| The albums and the pages | `src/core/lm_music.c` |
| Tags: ID3v1 and v2, Vorbis comments, and where a picture in them is | `src/core/lm_tags.c` |
| Music folders on screen, with Game folders | `src/core/lm_folders.c` |
| The player: a thread decoding the tracks in turn, made stereo at 48 kHz | `src/core/lm_player.c` |
| The decoders: dr_mp3, dr_flac, dr_wav (`third_party/dr_libs`) and stb_vorbis (`third_party/stb`), public domain | `src/core/lm_decoder.c` |
| The visualizer | `src/core/lm_visual.c`, and `<visualizer>` in `src/ui/shell.cpp` |
| Music CDs: the disc watcher's table of contents, the decoder's `cdda:<track>` | `src/core/lm_disc.c`, `lm_decoder.c`, `lm_cd_*` in `src/xbox/platform.c` and `src/host/platform.c` |
| The sound: xsdk's audio on the console, SDL's in lumen_sdl, a file in lumen_host | `lm_audio_*` in `src/xbox/platform.c`, `src/host/` |

The player decodes about 23 ms at a time and hands it to the sound, which holds about 43 ms on the console, so a pause
or a skip is heard at once and the dashboard's frames never wait on it. On the console the music goes to the front
left and right speakers.

lumen_host has no sound: it keeps the time the sound would take, and writes it to the file `LUMEN_AUDIO_OUT` names,
as 48 kHz stereo 32-bit floats, which the tests check (tests/run_host.sh, "Music").
