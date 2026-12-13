#!/usr/bin/env python3
"""Install the desktop icon using GdkPixbuf from the GNOME SDK."""
import pathlib
import sys

import gi

gi.require_version('GdkPixbuf', '2.0')
from gi.repository import GdkPixbuf

source, destination = map(pathlib.Path, sys.argv[1:])
destination.parent.mkdir(parents=True, exist_ok=True)
image = GdkPixbuf.Pixbuf.new_from_file_at_scale(str(source), 512, 512, True)
image.savev(str(destination), 'png', [], [])
