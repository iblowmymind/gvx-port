#!/bin/sh
#
# timezoneinput.csh
#
# Copyright (c) Xerox Corp. 1990, 1991
#
# This script asks for input from the user to set the local time zone.
# The user is presented the list of choices from the localTimeParameters
# file and asked to input the appropriate one for their zone.
# The user's input must match one of the choices.
#
# (The port's Bourne shell version of Xerox's C shell script, which the guest no longer
# has a C shell for; same questions, same answers, same file written.)

# make sure /usr/bin is on search path
case ":$PATH:" in
*:/usr/bin:*) ;;
*) PATH=$PATH:/usr/bin; export PATH ;;
esac

# make sure user is root
if [ "`/usr/ucb/whoami`" != "root" ]; then
	echo ""
	echo "You are not root, so we can't continue with this script."
	echo "Please login as root or lroot and run this script again."
	exit 1
fi

echo ""
echo ""
echo "Local time zone information has not been set on your machine."
echo ""
echo "This information must be set for GLOBALVIEW to operate correctly."
echo "You will be presented with a list of time zones.  You MUST select one of"
echo "these entries.  If your time zone is not presented, select the closest"
echo "time zone, you will need to modify /opt/XSoft/GVX/misc/localTimeParameters"
echo "for the correct time zone after the script completes (refer to the"
echo "'Installing SunOS' appendix in the VP 3.1 SOFTWARE INSTALLATION GUIDE:"
echo "6500 SERIES)"
echo ""

params=/XSoft/GVX/misc/localTimeParameters
# make sure localTimeParameters is there
if [ ! -f $params ]; then
	echo "$params has not been installed"
	echo "Run /XSoft/GVX/misc/timezoneinput.csh"
	exit 1
fi

# get local time zones (without a line of XXX, if there is one)
if egrep -s XXX $params >/dev/null 2>&1; then
	timezones=`grep -v XXX $params | awk '{print $1}'`
else
	timezones=`cat $params | awk '{print $1}'`
fi
set -- $timezones
number=$#
# the N-th time zone
nth() { echo "$timezones" | awk -v n="$1" '{ for (i = 1; i <= NF; i++) if (++c == n) { print $i; exit } }'; }

# want the timezones to print in three columns, with the numbers
# going down (e.g. column one has 1-6, column two has 7-12, etc.)
num_rows=`expr $number / 3`
diff=`expr $number - $num_rows - $num_rows - $num_rows`
if [ $diff != 0 ]; then num_rows=`expr $num_rows + 1`; fi

while :; do
	echo ""
	echo "The time zones are: "
	index=1
	while [ $index -le $num_rows ]; do
		col2=`expr $index + $num_rows`
		col3=`expr $col2 + $num_rows`
		# an extra space before one-digit numbers so the digits line up
		if [ $index -le 9 ]; then
			printf '\t %s. %s' $index "`nth $index`"
		else
			printf '\t%s. %s' $index "`nth $index`"
		fi
		if [ $col2 -le $number ]; then
			printf '\t\t %s. %s' $col2 "`nth $col2`"
		else
			printf '\t\t%s. %s' $col2 "`nth $col2`"
		fi
		if [ $col3 -le $number ]; then
			if [ $col3 -le 9 ]; then
				printf '\t\t %s. %s\n' $col3 "`nth $col3`"
			else
				printf '\t\t%s. %s\n' $col3 "`nth $col3`"
			fi
		else
			echo ""
		fi
		index=`expr $index + 1`
	done
	echo ""
	printf 'Please type the number that corresponds to your local time zone: '
	read input
	if [ "$input" = "" ]; then
		echo "You must input a value.  If your time zone is not presented, input the closest time zone."
		continue
	fi
	# make sure input is a number
	case "$input" in
	[0123456789]*) ;;
	*)	echo "Illegal option, please type a number between 1 and $number"
		continue ;;
	esac
	# check to see if input is valid
	if [ "$input" -lt 1 ] 2>/dev/null || [ "$input" -gt $number ] 2>/dev/null || ! [ "$input" -eq "$input" ] 2>/dev/null; then
		echo "Illegal option, please type the number of a time zone between 1 and $number"
		continue
	fi
	# get confirmation from user, if doesn't confirm, get info again
	echo ""
	echo "Your local time zone is: `nth $input`"
	printf 'Is this correct? (y/n) '
	read confirm
	if [ "$confirm" = "y" ] || [ "$confirm" = "Y" ]; then break; fi
done

# at this point, we have valid input, create localTimeZone
if ! nth $input > /XSoft/GVX/misc/localTimeZone; then
	echo "Problem creating /XSoft/GVX/misc/localTimeZone"
	exit 1
fi
echo ""
echo "Local time zone information has been installed."
echo ""

exit 0
