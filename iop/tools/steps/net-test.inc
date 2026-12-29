# ipconfig, ping, arp, nslookup, download. PCSX2's "Sockets" backend answers ping only with
# net.ipv4.ping_group_range on the host, and nslookup only when the host does not use systemd-resolved.
@include cmd.inc
@type ipconfig /all\n
@sleep 40
@shot net-20-ipconfig
@type cls\n
@type ping -n 3 192.0.2.1\n
@sleep 60
@type arp -a\n
@sleep 20
@shot net-21-ping-arp
@type cls\n
@type nslookup example.com\n
@sleep 60
@shot net-22-nslookup
@type cls\n
@type echo open @HOSTIP@ @HOSTPORT@> d:\f.txt\n
@type echo user ps2nt x>> d:\f.txt\n
@type echo quit>> d:\f.txt\n
@type ftp -n -s:d:\f.txt > d:\greet.txt\n
@sleep 200
@type dir d:\greet.txt\n
@type find /c "test line" d:\greet.txt\n
@sleep 40
@shot net-23-ftp-download
@stats
@type exit\n
@sleep 3
