# Translating the game's text

`translate` writes the game's text into PO files for a translation editor such as
[Poedit](https://poedit.net), and builds a package from the translated files. The package goes in
your save folder's Downloads, and the NeoTS2 launcher then offers the language.

## 1. Export the text

```
translate export "C:\Program Files\EA Games\The Sims 2 Ultimate Collection" Turkish C:\Translation
```

The language is the game's own name for it, or its number (Turkish is 34). The folder gets one PO
file per pack and kind, such as `Fun with Pets - SP9 - Interface.po` (menus, dialogs, panels) and
`Fun with Pets - SP9 - Objects.po` (object names, descriptions and pie menus). Export into a new
folder: it stops rather than write over PO files that are already there.

Each text is listed once, however many places use it. "Used at" says where it is used, and "Note"
gives Maxis's own note when the text has one. Texts that are only dots, dashes or spaces are left
out and stay as they are.

## 2. Translate

Open the PO files in Poedit and fill in what you like. Keep these as they are:

- Tokens that start with `$`, such as `$NameLocal:0`. The game fills them in.
- Line breaks (`\n`) where the English has them.

One translation is used everywhere its English text appears. When one place needs other wording,
add a message for that place with the "Used at" name as its context (`msgctxt`):

```
msgctxt "STR# 0x7F3A262A 0x00000081 #24"
msgid "For Sale"
msgstr "Satılık Ev"
```

Messages marked as needing work (fuzzy) aren't used.

## 3. Build the package

```
translate import "C:\Program Files\EA Games\The Sims 2 Ultimate Collection" Turkish C:\Translation "%USERPROFILE%\Documents\EA Games\The Sims™ 2 Ultimate Collection\Downloads\Translation - Turkish.package"
```

Name the package `Translation - <language>.package`, so the launcher finds it. Then pick the
language in the launcher. Every text you haven't translated yet shows in US English, so you can
build and try the translation as often as you like. For a language the install already has, those
texts keep the install's own wording instead.

## Good to know

- Some of the game's tables keep old English drafts under languages they were never translated
  into. Those would show in place of the current English, sometimes as the wrong pie menu choice,
  so the package also carries those tables with the current English. That makes it about 40 MB.
- The package replaces the install's tables. A mod in Downloads that changes the same object's text
  loses its change when its file name sorts before the translation's.
- Neighborhood, family and lot names and descriptions are saved in the neighborhoods themselves,
  not in the game's text, so they stay as they are.
- The game's main fonts (ITC Benguiat Gothic and Helvetica Neue) have the Turkish letters. Its
  LetterGothicStd font lacks ğ and ş.
