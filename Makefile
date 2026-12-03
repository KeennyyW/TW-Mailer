all: server client

server: twmailer-server.cpp readline.cpp readline.h
	g++ twmailer-server.cpp readline.cpp ldap_auth.cpp -o twmailer-server -lldap -llber

client: twmailer-client.cpp readline.cpp readline.h
	g++ twmailer-client.cpp readline.cpp -o twmailer-client

clean:
	rm -f twmailer-server twmailer-client