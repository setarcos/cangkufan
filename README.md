About
-----------
Cangkufan is an implementation of the Sokoban puzzle game invented by
Hiroyuki Imabayashi.

Cangkufan is the Chinese name for Sokoban.

Cangkufan was written by and is maintained by Pluto Yang yangyj.ee@gmail.com.
Current version of Cangkufan is 0.2.

Requirements
------------
GTK 4.

Installation
------------
Just 'make' then './cangkufan' to run.

Levels
------------
Cangkufan ships with the Microban set by David W. Skinner: 155 levels
in levels/1.xsb to levels/155.xsb (see levels/README.md for credits and
permission).

You can add your own levels in the levels/ directory, named N.xsb.
There is no fixed limit or required numbering: the available levels
are detected from the files present, so use the same numbering scheme
as the bundled set to extend it. The file format is described in
levels/xsb.format and shown in the example below:

	#######
	#     #
	#@$  .#
	#######

Sokoban and its associated marks are trademarks of Falcon Co., Ltd.
This project is not affiliated with or endorsed by Falcon Co., Ltd.

Keyboard control
--------
Left:		Left arrow key.
Right:		Right arrow key
Up:			Up arrow key
Down:		Down arrow key
Undo move:	BackSpace
Next level:	PageDown
Prev level: PageUp
Auto solve: S

Mouse control
----------
Click on an empty area to push the selected box or move the avatar there.

Current features
----------------
* Automatically save(load) current game to(from) $HOME/.sokoban/
* Unlimited undo
* Move history can also be saved to $HOME/.sokoban/default
* A high score list for best move and best push are saved in $HOME/.sokoban/high_score
* Can playback any solved level
* Use mouse to move the avatar
* Use mouse to push the box
* Automatic solver to finish the current level (Moves -> Auto solve, or S)

Future features
---------------
* Cleaner code
* Better art work

License
----------
Cangkufan is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 2 of the License, or (at your
option) any later version. See COPYING for details.

Copyrights
----------
* Copyright (C) 2003 Pluto Yang
* Sokoban was created by Hiroyuki Imabayashi; Sokoban Copyright (c) 1982
  Thinking Rabbit Inc. Japan.
