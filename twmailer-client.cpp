#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <iostream>
#include "readline.h"

//selbe funktion wie auch in twmailer-server.cpp

bool read_line(int sock_fd, std::string &line) {

    char buffer[1024];
    ssize_t n = readline(sock_fd, buffer, sizeof(buffer));

    if (n <= 0) {
        return false;
    }
    line = buffer;

    if (!line.empty() && line.back() == '\n') {
        line.pop_back();
    }
    return true;
}

//fragt receiver, subject, text, message auf dem Terminal ab.
//message endet mit einem '.'
//sendet alles in der richtigen Reihenfolge an den server und gibt die message des server aus OK / ERR

bool cmd_send(int sock_fd) {

    std::string receiver, subject, text, message;

    std::cout << "Receiver username: ";
    
    std::getline(std::cin, receiver);
    std::cout << "Subject: ";
    std::getline(std::cin, subject);

    
    while (std::getline(std::cin, text) && text != ".") {
        message = message + text + "\n";
    }

    std::string msg = "SEND\n" + receiver + "\n" + subject + "\n" + message + ".\n";
    send(sock_fd, msg.c_str(), msg.size(), 0);


    std::string response;
    if (!read_line(sock_fd, response)) {
        return false;
    }
    std::cout << "<< " << response << "\n";
    return true;
}

//sendet "LIST" an den Server, liest die Anzahl der Nachrichten und gibt diese aus
//liest dann diese Anzahl der Betreffs und gibt diese nummeriert aus.

bool cmd_list(int sock_fd) {

    std::string line;

    std::string msg = "LIST\n";

    send(sock_fd, msg.c_str(), msg.size(), 0);

    if (!read_line(sock_fd, line)) {
        return false;
    }
    std::cout << "<< " << line << "\n";

    int count = atoi(line.c_str());

    for (int i = 0; i < count; i++) {
        if (!read_line(sock_fd, line)) {
            return false;
        }
        std::cout << i + 1 << ": " << line << "\n";
    }

    return true;
}

//fragt message number ab und schickt sie mit "READ" an den server.
//Bei "OK" wird der Inhalt der Nachricht bis zu einem "." asugegeben.

bool cmd_read(int sock_fd) {

    std::string number, line;

    std::cout << "Message number: ";
    std::getline(std::cin, number);

    std::string msg = "READ\n" + number + "\n";
    send(sock_fd, msg.c_str(), msg.size(), 0);

    if (!read_line(sock_fd, line)) {
        return false;
    }
    std::cout << "<< " << line << "\n";

    if (line == "OK") {
        while (read_line(sock_fd, line) && line != ".") {
            std::cout << line << "\n";
        }
    }
    return true;
}


//fragt message number ab und schickt sie mit "DEL" an der Server.
//gibt die antwort des Servers aus OK/ERR
//returned false wenn die verbindung abbricht

bool cmd_del(int sock_fd) {

    std::string number, line;


    std::cout << "Message number: ";
    std::getline(std::cin, number);

    std::string msg = "DEL\n" + number + "\n";
    send(sock_fd, msg.c_str(), msg.size(), 0);

    if (!read_line(sock_fd, line)) {
        return false;
    }

    std::cout << "<< " << line << "\n";
    return true;
}


// liest username über input stream ein und password mittels getpass() 
// damit das passwort nicht im terminal angezeigt wird.
// sendet diese dann mit "LOGIN" an den Server und gibt die response aus.
// returned false wenn die Verbindung abbricht. 

bool cmd_login(int sock_fd) {
    std::string user, line;

    std::cout << "Username: ";
    std::getline(std::cin, user);
    std::string password = getpass("Password: ");

    std::string msg = "LOGIN\n" + user + "\n" + password + "\n";
    send(sock_fd, msg.c_str(), msg.size(), 0);

    if (!read_line(sock_fd, line)) {
        return false;
    }

    std::cout << "<< " << line << "\n";
    return true;
}



//erstellt einen client socket und konfiguerirt bzw. startet diesen.
//Baut per socket() und connect() eine verbundung zum server auf.
//In dem Loop werden die Befehle aus dem Terminal abgefragt und die korrekten Funktionen aufgerufen.
//Der Loop endet bei QUIT oder wenn der Server die verbindung abbricht (einer der command functions returned false).
//sobald die verbindung endet wird der socket mit close() geschlossen.

int main(int argc, char *argv[]) {

    if (argc != 3) {
        std::cerr << "Usage: " << argv[0] << " <ip> <port>\n";
        exit(1);
    }
    int port = atoi(argv[2]);

    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);

    if (inet_pton(AF_INET, argv[1], &server_addr.sin_addr) != 1) {
        std::cerr << "invalid ip address\n";
        exit(1);
    }

    int sock_fd = socket(AF_INET, SOCK_STREAM, 0);

    if (sock_fd == -1) {
        perror("socket error");
        return EXIT_FAILURE;
    }

    if (connect(sock_fd, (struct sockaddr*) &server_addr, sizeof(server_addr)) == -1) {
        perror("connect error");
        exit(1);
    }

    std::string cmd;
    bool connected = true;

    while (connected) {

        std::cout << "Command (LOGIN, SEND, LIST, READ, DEL, QUIT): ";
        if (!std::getline(std::cin, cmd)) {  
            break;
        }

        if (cmd == "SEND") {
            connected = cmd_send(sock_fd);
        }
        else if (cmd == "LIST") {
            connected = cmd_list(sock_fd);
        }
        else if (cmd == "READ") {
            connected = cmd_read(sock_fd);
        }
        else if (cmd == "DEL") {
            connected = cmd_del(sock_fd);
        }
        else if (cmd == "QUIT") {
            
            std::string msg = "QUIT\n";
            send(sock_fd, msg.c_str(), msg.size(), 0);
            break;
        }
        else if(cmd == "LOGIN") {
            connected = cmd_login(sock_fd);
        }
        else {
            std::cout << "unknown command\n";
        }
    }
    
    std::cerr << "server closed connection\n";
    

    close(sock_fd);
    return 0;
}