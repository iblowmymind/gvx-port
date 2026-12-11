# "set $line" splits ps/ipcs lines; on an empty line (macOS ipcs prints them) it lists every
# shell variable into pcr.log and the terminal.  "set -- $line" splits the same way and does not.
s/^\([	 ]*\)set \$line[	 ]*$/\1set -- $line/
