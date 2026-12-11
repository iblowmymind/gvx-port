# "set $line" splits ps/ipcs lines; on an empty line (macOS ipcs prints them) it lists every
# shell variable into pcr.log and the terminal.  "set -- $line" splits the same way and does not.
s/^\([	 ]*\)set \$line[	 ]*$/\1set -- $line/
# gvxctl ends the session when this script ends (GlobalView ended, or GVXPackage was killed
# and only its other processes are left): it needs this script's process id
/^\$XWS_TOPDIR\/system\/bin\/GVXPackage /i\
echo $$ > $XWS_TOPDIR/misc/XWSScript.pid
