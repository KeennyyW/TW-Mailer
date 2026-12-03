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
#include <filesystem>
#include <vector>
#include <algorithm>
#include <fstream>
#include <sys/file.h>
#include <fcntl.h>

#include "ldap_auth.h"

using namespace std::filesystem;

// Hilfsfunktion die den buffer von readline() in einen per Referrenz übergebenen string speichert und das '\n' am Ende entfernt da sonst inputs falsch gelesen werden
// returned false wenn es einen Fehler in readline() gab.

bool read_line(int client_fd, std::string &line) {

    char buffer[1024];
    ssize_t n = readline(client_fd, buffer, sizeof(buffer));

    if (n <= 0) {
        return false;
    }
    line = buffer;

    if (!line.empty() && line.back() == '\n') {
        line.pop_back();
    }
    return true;
}

// Hilfsfunktion welche schaut ob der eingegebene username valid ist. 
// erlaubt (a-z), (0-9) 

bool valid_user(const std::string &user) {

    if (user.empty() || user.size() > 8) {
        return false;
    }
    for (char c : user) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

// returned einen Vektor aus den IDs aller Nachrichten eines Benutzers user aus spool_dir als integer und aufsteigend sortiert.

std::vector<int> get_ids(const std::string &spool_dir, const std::string &user) {
    std::vector<int> ids;
    std::error_code ec;

    for (const auto &entry : directory_iterator(path(spool_dir) / user, ec)) {
        ids.push_back(std::stoi(entry.path().stem().string()));
    }

    std::sort(ids.begin(), ids.end());
    return ids;
}

// Returned den zusammengesetzen path bestehend aus spool_dir dem user und einer message id.
std::string msg_path(const std::string &spool_dir, const std::string &user, int id) {
    return spool_dir + "/" + user + "/" + std::to_string(id) + ".txt";
}

std::string blacklist_path(const std::string &spool_dir) {
    return spool_dir + "/blacklist.txt";
}

// prüft ob die übergebene ipv4 adresse in blacklist_path() "blacklist.txt" vorhanden ist 
// bzw. ob der timestamp jünger als 60 sekunden ist. 
// returned true, wenn die ip noch gesperrt ist. Sonst false.
// Ich nutze hier flock() mit LOCK_SH um sicherzustellen das das lesen des files nicht 
// möglich ist während ein anderer Prozess mit LOCK_EX das file gerade beschreibt. 


bool is_blacklisted(const std::string &client_ip, const std::string &spool_dir) {

    if (!client_ip.empty()) {
        
        int lock_fd = open(blacklist_path(spool_dir).c_str(), O_CREAT | O_RDWR, 0666);

        flock(lock_fd, LOCK_SH);

        std::ifstream file(blacklist_path(spool_dir));

        std::string line_ip;
        time_t line_time;

        while (file >> line_ip >> line_time) {
            if (line_ip == client_ip && time(nullptr) - line_time < 60) {
                flock(lock_fd, LOCK_UN);
                close(lock_fd);
                return true;
            }
            
        }

        flock(lock_fd, LOCK_UN);
        close(lock_fd);
        return false;
    }

    return false;
}

// schreibt eine ipv4 in blacklist_path() 
// hier wird mit LOCK_EX gelocked, da weder leser noch schreiber darauf zugreifen 
// darf. 
void blacklist_ip(const std::string &client_ip, const std::string &spool_dir) {
    create_directories(spool_dir);

    int lock_fd = open(blacklist_path(spool_dir).c_str(), O_CREAT | O_RDWR, 0644);

    flock(lock_fd, LOCK_EX);

    std::ofstream file(blacklist_path(spool_dir), std::ios::app);
    file << client_ip << " " << time(nullptr) << "\n";
    file.close();

    flock(lock_fd, LOCK_UN);
    close(lock_fd);
}


//Verarbeitet SEND command eines Clients. 
//Erwartet vom Client receiver, subject und eine Nachricht welche mit einem '.' abgeschlossen wird.
//Error checks für username mithilfe valid_user() und subject size.
//Speichert die message mithilfe ofstream im Ordner von receiver unter der nächsten freien id. 
//Anschließend wird die gesamte message in file geschrieben.
//schreibvorgang, daher flock() mit LOCK_EX

void handle_send(int client_fd, std::string &spool_dir, std::string &user) {

    std::string receiver, subject, line, body;

    if (!read_line(client_fd, receiver) ||
        !read_line(client_fd, subject)) {

        return;
    }

    while (read_line(client_fd, line) && line != ".") {
        body += line + "\n";
    }

    if (!valid_user(user) || !valid_user(receiver) || subject.size() > 80) {
        std::string msg = "ERR\n";
        send(client_fd, msg.c_str(), msg.size(), 0);
        return;
    }

    create_directories(path(spool_dir) / receiver);

    int lock_fd = open((spool_dir + "/" + receiver + ".lock").c_str(), O_CREAT | O_RDWR, 0666);
    flock(lock_fd, LOCK_EX);

    std::vector<int> ids = get_ids(spool_dir, receiver); 

    int new_id;
    if (ids.empty()) {
        new_id = 1;
    } else {
        new_id = ids.back() + 1;
    }

    std::ofstream file(msg_path(spool_dir, receiver, new_id));

    if (!file) {
        flock(lock_fd, LOCK_UN);
        close(lock_fd);

        std::string msg = "ERR\n";
        send(client_fd, msg.c_str(), msg.size(), 0);
        return;
    }

    file << user << "\n" << receiver << "\n" << subject << "\n" << body;
    file.close();

    flock(lock_fd, LOCK_UN);
    close(lock_fd);

    std::string msg = "OK\n";
    send(client_fd, msg.c_str(), msg.size(), 0);

}


//Verarbeitet LIST command eines Clients. 
//schreibt Anzahl der Nachrichten und jeweils den Betreff in die response welche gesendet wird.
// lesevorgang, daher flock() mit LOCK_SH
void handle_list(int client_fd, std::string &spool_dir, std::string &user) {


    int lock_fd = open((spool_dir + "/" + user + ".lock").c_str(), O_CREAT | O_RDWR, 0666);
    flock(lock_fd, LOCK_SH);

    std::vector<int> ids = get_ids(spool_dir, user);

    std::string response = std::to_string(ids.size()) + "\n";

    for (int id : ids) {
        std::ifstream file(msg_path(spool_dir, user, id));
        std::string line;
        std::getline(file, line);
        std::getline(file, line);
        std::getline(file, line);
        response += line + "\n";

    }
    
    flock(lock_fd, LOCK_UN);
    close(lock_fd);

    send(client_fd, response.c_str(), response.size(), 0);


}


//Verarbeitet READ command eines clients.
//Erwartet die nummer einer message. 
//bei einer validen nummer wird mittels ifstream die nachricht des files an der stellen n-1 ausgelesen 
// und mit getline() line by line in die response geschrieben welche wieder gesendet wird. 
// lesevorgang, daher flock() mit LOCK_SH
void handle_read(int client_fd, std::string &spool_dir, std::string &user) {

    std::string number;
    if (!read_line(client_fd, number)) {
        return;
    }

    std::vector<int> ids;

    int lock_fd = open((spool_dir + "/" + user + ".lock").c_str(), O_CREAT | O_RDWR, 0666);
    flock(lock_fd, LOCK_SH);

    ids = get_ids(spool_dir, user);


    int n = atoi(number.c_str());

    if (n < 1 || n > ids.size()) {
        flock(lock_fd, LOCK_UN);
        close(lock_fd);

        std::string msg = "ERR\n";
        send(client_fd, msg.c_str(), msg.size(), 0);
        return;
    }

    std::ifstream file(msg_path(spool_dir, user, ids[n - 1]));

    std::string response = "OK\n";
    std::string line;

    while (std::getline(file, line)) {
        response += line + "\n";
    }
    response += ".\n"; 

    flock(lock_fd, LOCK_UN);
    close(lock_fd);
    
    send(client_fd, response.c_str(), response.size(), 0);

}

//Verabeitet DEL command. 
//erwartet user und die nummer einer message.
//nachdem geprüft wird ob die Nachricht existiert wird diese mithile remove() aus <filesystem> gelöscht
// schreibvorgang, daher flock() mit LOCK_EX
void handle_del(int client_fd, std::string &spool_dir, std::string &user) {

    std::string number;
    if (!read_line(client_fd, number)) {
        return;
    }

    std::vector<int> ids;

    int lock_fd = open((spool_dir + "/" + user + ".lock").c_str(), O_CREAT | O_RDWR, 0666);
    flock(lock_fd, LOCK_EX);

    ids = get_ids(spool_dir, user);

    int n = atoi(number.c_str());

    if (n < 1 || n > (int)ids.size() || !remove(msg_path(spool_dir, user, ids[n - 1]))) {

        flock(lock_fd, LOCK_UN);
        close(lock_fd);

        std::string msg = "ERR\n";
        send(client_fd, msg.c_str(), msg.size(), 0);
        return;
    }


    flock(lock_fd, LOCK_UN);
    close(lock_fd);

    std::string msg = "OK\n";
    send(client_fd, msg.c_str(), msg.size(), 0);


}

// Erwartet username und password, prüft zuerst ob die übergebene IP geblacklistet ist 
// und authenticated den user dann mithilfe von ldap_authenticate()
// returned jeweils einen leeren string wenn der user geblacklistet ist bzw. 
// das password nicht stimmt. 
std::string handle_login(int client_fd, std::string &client_ip, std::string &spool_dir) {

    std::string user, password;

    if (!read_line(client_fd, user) || !read_line(client_fd, password)) {
        return "";
    }

    if (is_blacklisted(client_ip, spool_dir)) {
        return "";
    }

    if (!ldap_authenticate(user, password)) {
        return "";
    }

    return user;
}


// liesst in jedem while-Durchlauf die Commands und ruft die passende handler Funktion auf. 
//Loop endet bei "QUIT"
// jeder command prüft ob session_user gesetzt ist.

void handle_client(int client_fd, std::string &spool_dir, std::string client_ip) {

    std::string cmd;
    std::string session_user;
    int login_attempts = 0;

    while (read_line(client_fd, cmd)) {


        if (cmd == "SEND" && !session_user.empty()) {
            handle_send(client_fd, spool_dir, session_user);
        }
        else if (cmd == "LIST" && !session_user.empty()) {
            handle_list(client_fd, spool_dir, session_user);
        }
        else if (cmd == "READ" && !session_user.empty()) {
            handle_read(client_fd, spool_dir, session_user);
        }
        else if (cmd == "DEL" && !session_user.empty()) {
            handle_del(client_fd, spool_dir, session_user);
        }
        else if (cmd == "QUIT") {
            break;
        }
        else if (cmd == "LOGIN") {
            
            // wenn handle_login() einen leeren string returned
            // wird login_attempts erhöht und ein ERR geschickt.
            // bei login_attempts >= 3 wird die ip geblacklistet. 
            // wenn  handle_login() den user returned wird dieser als
            // session_user gesetzt.

            std::string user = handle_login(client_fd, client_ip, spool_dir);

            if (user.empty()) {
                login_attempts++;
                std::string msg = "ERR\n";
                send(client_fd, msg.c_str(), msg.size(), 0);

                if (login_attempts >= 3) {
                    blacklist_ip(client_ip, spool_dir);
                    break;
                }
            }
            else {
                std::string msg = "OK\n";
                send(client_fd, msg.c_str(), msg.size(), 0);
                session_user = user;
            }
            
        }
        else {
            break;
        }
    }
}


//main erstellt, konfiguriert und startet den server-socket mit TCP und IPv4.
//bindet an der Port aus den eingaben in argv. 
// pro client wird der prozess geforked und jedes Kind ruft dann handle_client() 
// mit seinem client file descriptor auf. 
// signal(SIGCHLD, SIG_IGN) verhindert Zombies. 
//sobald aus handle_client() returned wird, wird mittles close() die verbindung geschlossen, 
// und das Kind ruft close() und _exit() auf. 

int main(int argc, char *argv[]) {

    // nimmt die arguments port und directoryname
    if (argc != 3) {
        std::cerr << "Usage: ./twmailer-server <port> <mail-spool-directoryname>";
        exit(1);
    }
    int port = std::stoi(argv[1]);
    std::string mail_spool_directoryname = argv[2]; 

    int socket_fd;
    struct sockaddr_in my_addr;

    socket_fd = socket(AF_INET, SOCK_STREAM, 0);

    if (socket_fd == -1) {
        perror("socket error");
        return EXIT_FAILURE;
    }

    memset(&my_addr, 0, sizeof(my_addr));
    my_addr.sin_family = AF_INET;
    my_addr.sin_port = htons(port); // hier der port von argv
    my_addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(socket_fd, (struct sockaddr*) &my_addr, sizeof(my_addr)) == -1) {
        perror("bind error");
        exit(1);
    }
    
    if (listen(socket_fd, 5) == -1) {
        perror("listen error");
        return EXIT_FAILURE;
    }
 
   struct sockaddr_in client_addr;
   socklen_t addrlen = sizeof(client_addr);

   signal(SIGCHLD, SIG_IGN);

   while(true) {

        // listend auf dem port bis sich ein client mit seinem socket verbindet 
        std::cout << "listening... " << "\n";

        // wenn sich ein client verbindet bekommt dieser ein eigenen file descriptor 
        int client_fd = accept(socket_fd, (struct sockaddr*) &client_addr, &addrlen);


        if (client_fd == -1) {
            perror("accept error");
            continue;
        }

        // get client ipv4 with inet_ntoa()
        std::string ip = inet_ntoa(client_addr.sin_addr);

        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            close(client_fd);
        }
        else if (pid == 0) { // child process
            close(socket_fd);

            handle_client(client_fd, mail_spool_directoryname, ip);
            close(client_fd);
            _exit(0);
        } 
        else { // parent process
            close(client_fd);  
        }
   }
   
    return 0;

}

