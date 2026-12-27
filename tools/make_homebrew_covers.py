#!/usr/bin/env python3
"""Draws the covers that come with Lumen for homebrew, ui/covers/<name>.png, which it matches by the app's folder or name
(BundledCover in src/ui/shell.cpp).
Original artwork, in the font Lumen has (ui/fonts). Needs rsvg-convert (librsvg).

  python3 tools/make_homebrew_covers.py"""

import math
import pathlib
import re
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
W,H=440,605
def cover(name, bg1, bg2, glow, accent, art, lines, size, sub):
    y0=H-62-(len(lines)-1)*size*.98-34
    t="".join(f'<text x="34" y="{y0+i*size*.98:.0f}" font-family="Lato Latin,LatoLatin,Lato" font-weight="700" font-size="{size}" fill="#fff" letter-spacing="-0.5">{l}</text>' for i,l in enumerate(lines))
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">
<defs>
<linearGradient id="bg" x1="0" y1="0" x2=".6" y2="1"><stop offset="0" stop-color="{bg1}"/><stop offset="1" stop-color="{bg2}"/></linearGradient>
<radialGradient id="glow" cx=".5" cy=".5" r=".5"><stop offset="0" stop-color="{glow}" stop-opacity=".75"/><stop offset="1" stop-color="{glow}" stop-opacity="0"/></radialGradient>
<linearGradient id="metal" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ffffff"/><stop offset="1" stop-color="#c3cfdd"/></linearGradient>
<linearGradient id="acc" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{accent[0]}"/><stop offset="1" stop-color="{accent[1]}"/></linearGradient>
<linearGradient id="shade" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{bg2}" stop-opacity="0"/><stop offset=".6" stop-color="{bg2}" stop-opacity=".9"/></linearGradient>
</defs>
<rect width="{W}" height="{H}" fill="url(#bg)"/>
<ellipse cx="220" cy="248" rx="270" ry="270" fill="url(#glow)"/>
{art}
<rect y="370" width="{W}" height="235" fill="url(#shade)"/>
<rect width="{W}" height="52" fill="#000" fill-opacity=".28"/>
<rect x="34" y="20" width="12" height="12" rx="3" fill="url(#acc)"/>
<text x="56" y="32" font-family="Lato Latin,LatoLatin,Lato" font-weight="700" font-size="17" letter-spacing="3.5" fill="#fff" fill-opacity=".92">HOMEBREW</text>
{t}
<rect x="34" y="{H-70}" width="54" height="5" rx="2.5" fill="url(#acc)"/>
<text x="34" y="{H-32}" font-family="Lato Latin,LatoLatin,Lato" font-size="21" fill="#fff" fill-opacity=".8">{sub}</text>
</svg>'''

# A game disc, with an open padlock in front.
god=f'''<g transform="translate(220,232)">
<circle r="150" fill="#fff" fill-opacity=".13"/><circle r="150" fill="none" stroke="#fff" stroke-opacity=".38" stroke-width="3"/>
<circle r="122" fill="none" stroke="#fff" stroke-opacity=".16" stroke-width="2"/><circle r="96" fill="none" stroke="#fff" stroke-opacity=".16" stroke-width="2"/>
<path d="M0,0 L{150*math.cos(math.radians(-62)):.1f},{150*math.sin(math.radians(-62)):.1f} A150,150 0 0 1 {150*math.cos(math.radians(-28)):.1f},{150*math.sin(math.radians(-28)):.1f} Z" fill="#fff" fill-opacity=".16"/>
<path d="M0,0 L{150*math.cos(math.radians(118)):.1f},{150*math.sin(math.radians(118)):.1f} A150,150 0 0 1 {150*math.cos(math.radians(152)):.1f},{150*math.sin(math.radians(152)):.1f} Z" fill="#fff" fill-opacity=".12"/>
<path d="M-44,8 V-44 A44,44 0 0 1 44,-44 V-34" transform="translate(0,-22)" fill="none" stroke="url(#metal)" stroke-width="23" stroke-linecap="round"/>
<rect x="-80" y="-14" width="160" height="126" rx="20" fill="url(#acc)"/>
<rect x="-80" y="-14" width="160" height="126" rx="20" fill="none" stroke="#fff" stroke-opacity=".4" stroke-width="2"/>
<circle cy="38" r="16" fill="#3b1c02"/><path d="M-7,44 L7,44 L11,78 L-11,78 Z" fill="#3b1c02"/>
</g>'''
# A pad, being tested: ticks ringing out from its buttons, and a trace under it.
pad='''<g transform="translate(220,212)">
<circle r="158" fill="none" stroke="#fff" stroke-opacity=".16" stroke-width="2"/><circle r="188" fill="none" stroke="#fff" stroke-opacity=".09" stroke-width="2"/>
<path d="M-88,-70 C-60,-84 -46,-66 -26,-66 H26 C46,-66 60,-84 88,-70 C124,-54 152,34 146,76 C142,106 106,112 86,84 C72,62 60,46 40,46 H-40 C-60,46 -72,62 -86,84 C-106,112 -142,106 -146,76 C-152,34 -124,-54 -88,-70 Z" fill="url(#metal)"/>
<circle cx="-76" cy="-22" r="25" fill="#16323a"/><circle cx="-76" cy="-22" r="15" fill="#2d5661"/>
<circle cx="36" cy="16" r="21" fill="#16323a"/><circle cx="36" cy="16" r="12" fill="#2d5661"/>
<path d="M-45,-1 h14 v11 h11 v14 h-11 v11 h-14 v-11 h-11 v-14 h11 Z" fill="#16323a"/>
<circle cx="80" cy="-48" r="11" fill="#eec23c"/><circle cx="80" cy="0" r="11" fill="#5cc25c"/><circle cx="56" cy="-24" r="11" fill="#4f9be8"/><circle cx="104" cy="-24" r="11" fill="#e05555"/>
<circle cx="0" cy="-30" r="12" fill="url(#acc)"/>
</g>
<polyline points="34,352 128,352 146,352 160,322 182,378 202,334 216,352 406,352" fill="none" stroke="url(#acc2)" stroke-width="7" stroke-linejoin="round" stroke-linecap="round"/>'''.replace("url(#acc2)","#7ff0d8")
# A hard drive with its lid off, its platter's partitions, the last one mended in.
def arc(r1,r2,a,b):
    p=lambda r,t:(r*math.cos(math.radians(t)),r*math.sin(math.radians(t)))
    x=[*p(r2,a),*p(r2,b),*p(r1,b),*p(r1,a)]; big=1 if b-a>180 else 0
    return f"M{x[0]:.1f},{x[1]:.1f} A{r2},{r2} 0 {big} 1 {x[2]:.1f},{x[3]:.1f} L{x[4]:.1f},{x[5]:.1f} A{r1},{r1} 0 {big} 0 {x[6]:.1f},{x[7]:.1f} Z"
hdd=f'''<g transform="translate(220,216) scale(.88)">
<rect x="-122" y="-158" width="244" height="316" rx="22" fill="url(#metal)"/>
<rect x="-108" y="-144" width="216" height="288" rx="14" fill="#1a2548"/>
<g fill="#8b99b3"><circle cx="-108" cy="-144" r="0"/></g>
<g transform="translate(0,-36)">
<circle r="98" fill="#dfe7f2"/>
<path d="{arc(40,90,-60,120)}" fill="#8fa6c9"/><path d="{arc(40,90,124,212)}" fill="#b3c3dc"/><path d="{arc(40,90,216,296)}" fill="url(#acc)"/>
<circle r="27" fill="#1a2548"/><circle r="15" fill="#dfe7f2"/></g>
<path d="M78,112 L20,18" stroke="url(#metal)" stroke-width="15" stroke-linecap="round"/><circle cx="78" cy="112" r="21" fill="url(#metal)"/><circle cx="78" cy="112" r="8" fill="#1a2548"/>
<circle cx="-58" cy="98" r="35" fill="url(#acc)"/><path d="M-74,99 L-62,111 L-41,87" fill="none" stroke="#fff" stroke-width="9" stroke-linecap="round" stroke-linejoin="round"/>
</g>'''
# A swan, its neck the curve of a disc's edge, on the disc.
swan=f'''<g transform="translate(220,216)">
<circle r="152" fill="#fff" fill-opacity=".12"/><circle r="152" fill="none" stroke="#fff" stroke-opacity=".36" stroke-width="3"/>
<circle r="118" fill="none" stroke="#fff" stroke-opacity=".14" stroke-width="2"/><circle r="84" fill="none" stroke="#fff" stroke-opacity=".14" stroke-width="2"/>
<path d="{arc(30,150,-70,-34)}" fill="#fff" fill-opacity=".12"/>
<path d="M-62,60 C-20,20 -78,-18 -66,-62 C-58,-92 -22,-94 -14,-66" fill="none" stroke="url(#metal)" stroke-width="24" stroke-linecap="round"/>
<path d="M-24,-74 L20,-50 L-14,-48 Z" fill="url(#acc)"/><circle cx="-24" cy="-72" r="4" fill="#20304a"/>
<path d="M-84,48 C-40,34 -6,44 24,14 C50,-10 82,-20 124,-28 C122,8 116,34 98,58 C78,86 40,98 0,98 C-44,98 -84,84 -84,48 Z" fill="url(#metal)"/>
<path d="M4,62 C42,56 74,34 98,4 M16,80 C52,74 78,56 98,34" fill="none" stroke="#9fb0c6" stroke-width="6" stroke-linecap="round"/>
<path d="M-122,112 H122 M-84,130 H84" stroke="#fff" stroke-opacity=".45" stroke-width="6" stroke-linecap="round"/>
</g>'''
# A hand of cards and its chips.
def card(angle, color, pip, rank):
    return f'''<g transform="translate(220,310) rotate({angle}) translate(0,-118)"><rect x="-58" y="-84" width="116" height="168" rx="13" fill="url(#metal)" stroke="#1a1230" stroke-opacity=".35" stroke-width="2"/>
<text x="-46" y="-48" font-family="Lato Latin,LatoLatin,Lato" font-weight="700" font-size="34" fill="{color}">{rank}</text><path transform="translate(0,8) scale(1.5)" d="{pip}" fill="{color}"/></g>'''
SPADE="M0,-26 C8,-12 26,-4 26,10 C26,22 12,25 4,15 L9,28 H-9 L-4,15 C-12,25 -26,22 -26,10 C-26,-4 -8,-12 0,-26 Z"
HEART="M0,26 C-10,12 -27,4 -27,-11 C-27,-25 -8,-28 0,-13 C8,-28 27,-25 27,-11 C27,4 10,12 0,26 Z"
DIAMOND="M0,-28 L21,0 L0,28 L-21,0 Z"
def chip(x, y, fill):
    ticks="".join(f'<path d="{arc(25,34,t,t+24)}" fill="#fff"/>' for t in range(0,360,60))
    return f'<g transform="translate({x},{y})"><circle r="34" fill="{fill}"/>{ticks}<circle r="19" fill="none" stroke="#fff" stroke-opacity=".6" stroke-width="2"/></g>'
cards=card(-30,"#26324a",SPADE,"10")+card(-8,"#d8434a",HEART,"Q")+card(14,"#26324a",SPADE,"K")+card(36,"#d8434a",DIAMOND,"A")+chip(126,334,"#3d8fe0")+chip(178,350,"#e0503f")
# The sun going down behind hills, a first star out.
dusk='''<g>
<circle cx="220" cy="236" r="92" fill="url(#acc)"/>
<g fill="#fff"><circle cx="78" cy="112" r="3"/><circle cx="132" cy="84" r="2"/><circle cx="318" cy="96" r="2.5"/><circle cx="386" cy="150" r="2"/><circle cx="54" cy="188" r="2"/>
<path d="M352,104 L357,121 L374,126 L357,131 L352,148 L347,131 L330,126 L347,121 Z"/></g>
<g stroke="#ffe2b0" stroke-opacity=".55" stroke-width="5" stroke-linecap="round"><path d="M96,206 H18 M100,236 H40 M344,206 H422 M340,236 H400"/></g>
<path d="M0,292 C60,238 104,252 150,280 C198,310 240,250 300,238 C352,228 400,262 440,284 V605 H0 Z" fill="#5b2f6b"/>
<path d="M0,334 C70,286 130,300 196,324 C262,346 330,290 440,318 V605 H0 Z" fill="#38204f"/>
<path d="M0,372 C90,340 180,362 250,366 C330,370 380,346 440,352 V605 H0 Z" fill="#1f1536"/>
</g>'''
# A rocket climbing past a ringed planet.
ship='''<g>
<g fill="#fff"><circle cx="62" cy="96" r="3"/><circle cx="120" cy="140" r="2"/><circle cx="392" cy="246" r="3"/><circle cx="366" cy="322" r="2"/><circle cx="52" cy="250" r="2"/><circle cx="230" cy="82" r="2"/><circle cx="300" cy="352" r="2.5"/></g>
<g transform="translate(338,128)"><circle r="34" fill="#7d8cf0"/><path d="M-30,-14 A34,34 0 0 1 14,-31" stroke="#fff" stroke-opacity=".4" stroke-width="5" fill="none" stroke-linecap="round"/><ellipse rx="60" ry="14" transform="rotate(-20)" fill="none" stroke="#c9d1ff" stroke-width="5"/></g>
<g transform="translate(200,232) rotate(38)">
<path d="M-20,88 C-32,130 -10,146 0,186 C10,146 32,130 20,88 Z" fill="url(#acc)"/><path d="M-9,88 C-14,112 -4,122 0,142 C4,122 14,112 9,88 Z" fill="#fff" fill-opacity=".85"/>
<path d="M-38,30 L-78,84 L-74,104 L-32,80 Z M38,30 L78,84 L74,104 L32,80 Z" fill="url(#acc)"/>
<path d="M0,-134 C42,-92 48,-20 34,88 H-34 C-48,-20 -42,-92 0,-134 Z" fill="url(#metal)"/>
<path d="M0,-134 C20,-114 32,-88 37,-62 H-37 C-32,-88 -20,-114 0,-134 Z" fill="#33407c"/>
<circle cy="-18" r="21" fill="#33407c"/><circle cy="-18" r="13" fill="#8fd6ff"/>
</g></g>'''
# A kart's wheel at speed, on a chequered flag.
flag="".join(f'<rect x="{x*44}" y="{84+y*44}" width="44" height="44" fill="#fff" fill-opacity="{.17 if (x+y)%2 else .03}"/>' for x in range(10) for y in range(7))
kart=f'''<g transform="skewY(-6) translate(0,24)">{flag}</g>
<g transform="translate(232,226)">
<g stroke="url(#acc)" stroke-linecap="round" fill="none"><path d="M-206,-56 H-140 M-214,0 H-150 M-206,56 H-140" stroke="#ffd34d" stroke-width="11"/></g>
<circle r="126" fill="#171a22"/><circle r="126" fill="none" stroke="#3a4050" stroke-width="12" stroke-dasharray="22 11"/>
<circle r="84" fill="url(#metal)"/><circle r="66" fill="#262b38"/>
{"".join(f'<path transform="rotate({a})" d="M-11,-20 L-15,-68 H15 L11,-20 Z" fill="url(#acc)"/>' for a in range(0,360,72))}
<circle r="25" fill="url(#metal)"/><circle r="10" fill="#262b38"/>
</g>'''
# A shopping bag taking a download in.
bag='''<g transform="translate(220,222)">
<path d="M-48,-54 V-84 A48,48 0 0 1 48,-84 V-54" fill="none" stroke="#fff" stroke-opacity=".9" stroke-width="15" stroke-linecap="round"/>
<path d="M-104,-66 H104 L122,112 A20,20 0 0 1 102,134 H-102 A20,20 0 0 1 -122,112 Z" fill="url(#metal)"/>
<circle cx="-48" cy="-42" r="8" fill="#5c6f8e"/><circle cx="48" cy="-42" r="8" fill="#5c6f8e"/>
<path d="M-17,-18 H17 V30 H46 L0,80 L-46,30 H-17 Z" fill="url(#acc)"/><rect x="-54" y="92" width="108" height="14" rx="7" fill="url(#acc)"/>
</g>'''
COVERS = {
 "GOD Unlocker":cover("g","#b5440f","#3d1009","#ffb347",("#ffd76a","#f0a020"),god,["GOD","Unlocker"],62,"Games on Demand"),
 "GamePad 36ster":cover("p","#0f8a83","#06282f","#43e0c4",("#7ff0d8","#28b79c"),pad,["GamePad","36ster"],62,"Controller tester"),
 "HDD Compatibility Fixer":cover("h","#4456d0","#141a45","#8fa2ff",("#ff9d6b","#f0603a"),hdd,["HDD","Compatibility","Fixer"],50,"Hard drive partitions"),
 # xenosworks' catalogue, which the homebrew plugin installs from: matched by the folder each goes in, its id there.
 "swanstation":cover("s","#5668a8","#171d3a","#a9b8ff",("#ffb35c","#f0803a"),swan,["SwanStation"],62,"PlayStation emulator"),
 "balatro360":cover("b","#2c7a5b","#0c2530","#5fe0a4",("#ffd76a","#f0a020"),cards,["Balatro360"],62,"Poker roguelike port"),
 "dusklight":cover("d","#e07a4a","#251340","#ffc27a",("#fff0b8","#ffb04a"),dusk,["Dusklight"],62,"GameCube adventure port"),
 "starship":cover("t","#2b3590","#0a0d2c","#6d7dff",("#ffb547","#f0503a"),ship,["Starship"],62,"N64 space shooter port"),
 "ctr360":cover("c","#d0402f","#2c0b16","#ff9a4a",("#ffd34d","#f09a1a"),kart,["CTR360"],62,"PlayStation kart racer port"),
 "homebrew-app-store":cover("a","#1f8fc4","#0b2140","#6fd6ff",("#5fdc8a","#28a862"),bag,["Homebrew","App Store"],62,"Find and install homebrew"),
}

with tempfile.TemporaryDirectory() as work:
    work = pathlib.Path(work)
    (work / "fonts.conf").write_text(f'<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd"><fontconfig>'
                                     f'<dir>{ROOT}/ui/fonts</dir><cachedir>{work}/cache</cachedir></fontconfig>')
    (ROOT / "ui/covers").mkdir(exist_ok=True)
    for name, svg in COVERS.items():
        file = "ui/covers/" + re.sub("[^a-z0-9]+", "-", name.lower()).strip("-") + ".png"
        subprocess.run(["rsvg-convert", "-o", str(ROOT / file)], input=svg.encode(), check=True,
                       env={"FONTCONFIG_FILE": str(work / "fonts.conf"), "PATH": "/usr/bin:/usr/local/bin:/opt/homebrew/bin"})
        print(file)
