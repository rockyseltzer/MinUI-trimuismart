#!/bin/sh
# Arcade Names: write map.txt display names for the CPS-1, CPS-2 and Neo Geo
# ROM folders. Names only: no ROM is moved, renamed or deleted. The first
# map.txt it replaces is kept as .map.txt.bak (hidden); later runs leave that
# backup alone. names.txt holds the FB Alpha titles for these three systems.

PAK_DIR="$(dirname "$0")"
NAMES="$PAK_DIR/names.txt"
ROMS="$SDCARD_PATH/Roms"
exec >"$LOGS_PATH/Arcade Names.txt" 2>&1

summary=""
for dir in "$ROMS"/*"(CPS1)" "$ROMS"/*"(CPS2)" "$ROMS"/*"(NEOGEO)"; do
	[ -d "$dir" ] || continue
	has_zip=0
	for zip in "$dir"/*.[zZ][iI][pP]; do
		[ -f "$zip" ] && has_zip=1 && break
	done
	[ "$has_zip" = 1 ] || continue
	[ -f "$dir/map.txt" ] && [ ! -f "$dir/.map.txt.bak" ] && mv "$dir/map.txt" "$dir/.map.txt.bak"
	counts=$(for f in "$dir"/*; do printf '%s\n' "${f##*/}"; done | awk -v NAMES="$NAMES" -v OUT="$dir/map.txt" '
		BEGIN { FS = "\t"; while ((getline line < NAMES) > 0) { split(line, f, "\t"); title[f[1]] = f[2] } }
		tolower($0) ~ /\.zip$/ {
			base = substr($0, 1, length($0) - 4)
			if (base == "neogeo") { printf "%s\t.Neo Geo BIOS\n", $0 > OUT; next }
			if (base in title) { printf "%s\t%s\n", $0, title[base] > OUT; named++ }
			else missing++
		}
		END { print named + 0, missing + 0 }')
	named=${counts% *}
	missing=${counts#* }
	folder=$(basename "$dir")
	echo "$folder: $named named, $missing not found"
	summary="$summary$folder: $named named
"
done

if [ -z "$summary" ]; then
	say.elf "No arcade games found.
Put CPS-1, CPS-2 or Neo Geo zips
in their Roms folders first."
else
	say.elf "$(printf '%s' "$summary")"
fi
sync
