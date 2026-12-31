/*
   LSearch - A fast file search utility
   Copyright © 2026 LSearch contributors

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 2 of the License, or
   (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, see <http://www.gnu.org/licenses/>.
   */

#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

// Lets other programs search the index of the running app, see data/lsearch-dbus.md

#define FSEARCH_DBUS_INTERFACE "io.github.sublet2000.LSearch1"
// The app is running, but it has no index yet
#define FSEARCH_DBUS_ERROR_NOT_READY FSEARCH_DBUS_INTERFACE ".Error.NotReady"

G_END_DECLS
