#!/bin/sh
# logon.sh: log on at the logon sheet of the running session and wait for the desktop.
# The user, domain and organization are GVX_TEST_USER (Admin), GVX_TEST_DOMAIN (Home),
# GVX_TEST_ORG (Xerox); the password is GVX_TEST_PASSWORD (required, never stored here).
# Passes when the logon sheet is gone, the user's desktop exists in data/desktops, its
# window is shown and the session is still running a minute later.
. "$(dirname "$0")/lib.sh"
need xdotool import
user=${GVX_TEST_USER:-Admin}
domain=${GVX_TEST_DOMAIN:-Home}
org=${GVX_TEST_ORG:-Xerox}
[ -n "$GVX_TEST_PASSWORD" ] || fail "GVX_TEST_PASSWORD is not set"
session_running || fail "no session is running"
w=$(window "Logon Option Sheet")
[ -n "$w" ] || fail "no logon sheet"

# the sheet's first page: Name, Password, Default Domain, Default Organization (offsets in
# its window) and Start; without a workspace a second page asks whether to create one
# (YES is preset) with its own Start
second_page() {
    origin "$1"
    # the band of the Name field is empty on the second page
    m=$(import -window root -crop 300x24+$((X + 150))+$((Y + 75)) -colorspace gray -format '%[fx:mean]' info:)
    awk -v m="$m" 'BEGIN { exit !(m > 0.995) }'
}
# the sheet's header band is drawn (a sheet that has just appeared is still blank)
painted() {
    origin "$1"
    m=$(import -window root -crop 400x24+$X+$Y -colorspace gray -format '%[fx:mean]' info:)
    awk -v m="$m" 'BEGIN { exit !(m < 0.98) }'
}
wait_for 120 "logon sheet drawn" painted "$w" || fail "the logon sheet is not drawn"
if ! second_page "$w"; then
    type_into "$w" 219 85 "$user"
    type_into "$w" 219 117 "$GVX_TEST_PASSWORD"
    # the domain and organization fields are filled in once a desktop exists
    if [ -z "$(ls -d "$GVX_HOME"/data/desktops/*/"$user::$domain::$org" 2>/dev/null)" ]; then
        type_into "$w" 222 169 "$domain"
        type_into "$w" 222 201 "$org"
    fi
    click "$w" 390 12
fi
sheet_gone() { ! xdotool search --onlyvisible --name 'Logon Option Sheet' >/dev/null 2>&1; }
end=$(( $(date +%s) + 600 ))
clicked=0
until sheet_gone; do
    [ "$(date +%s)" -lt "$end" ] || fail "the logon sheet stays"
    w=$(window "Logon Option Sheet")
    if [ "$clicked" = 0 ] && [ -n "$w" ] && second_page "$w"; then
        say "creating the workspace"
        click "$w" 434 12
        clicked=1
    fi
    sleep 3
done
say "logon sheet gone"
wait_for 600 "desktop $user::$domain::$org" \
    sh -c "ls -d '$GVX_HOME'/data/desktops/*/'$user::$domain::$org' >/dev/null 2>&1" ||
    fail "no desktop for $user::$domain::$org"
wait_for 300 "the desktop's window" has_window "GlobalView Workspace" || fail "no desktop window"
sleep 60
session_running || fail "the session ended after logon"
has_window "Logon Option Sheet" && fail "the logon sheet came back"
pass "logon as $user:$domain:$org"
