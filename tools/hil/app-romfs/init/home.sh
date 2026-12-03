# home directories of users, executed by home.service: add a directory for each user
# of /etc/passwd which needs it (permissions of libc enabled)
mkdir /home
chmod 755 /home
mkdir /home/user
chmod 700 /home/user
chown 1000:1000 /home/user
# end without message "Exit" of dsh
exit
