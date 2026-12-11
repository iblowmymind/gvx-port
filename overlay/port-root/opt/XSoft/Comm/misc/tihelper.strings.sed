# tihelper finds Clearinghouses with an expanding-ring broadcast.  With
# TI_force_expanding_ring 5 it widens the ring after the first round (local network) four
# more times, with hop counts 1 to 4.  It redoes this search before a Clearinghouse lookup
# while it knows no Clearinghouse beyond its first ones and the last search is more than
# 30 seconds old: every lookup, on a network with one Clearinghouse.  A ring with a hop
# count reaches only the networks that many routers away; a NetHub segment has none, so
# each of those rounds ends after the Packet Exchange timeout of 3 seconds, and the
# lookup's answer comes after about 17 seconds, when courmux has already dropped the
# request (15 s).  58adm's Add File Drawer then said "User, alias, or group name could not
# be validated" for every owner.  With 1 the search ends after the first round (2 s).
s/^"TI_force_expanding_ring" "5"$/"TI_force_expanding_ring" "1"/
