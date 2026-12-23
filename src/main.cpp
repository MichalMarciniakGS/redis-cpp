#include <iostream>
#include <cstdlib>
#include <string>
#include <ranges>
#include <string_view>
#include <iostream>
#include <vector>
#include <algorithm>
#include <cstring>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <thread>
#include <unordered_map>
#include <chrono>
#include <source_location>

using TimePoint = std::chrono::system_clock::time_point;

struct streamId {
    uint64_t mainId = 0;
    uint64_t suffixId = 0;
};

struct streamVal {
    std::string valName;
    std::string val;
};

struct streamEntry {
    //streamId strId;
    std::string strId;
    std::vector<streamVal> strPairs;
};

std::unordered_map<std::string,std::pair<std::string,TimePoint>> allKeys;
std::unordered_map<std::string, std::vector<streamEntry>> allStreams;

template <typename T>
constexpr std::string_view raw_name() {
    return std::source_location::current().function_name();
}

template <typename T>
constexpr std::string_view type_name() {
    using CleanT = std::remove_cvref_t<T>;

    if constexpr (std::is_same_v<CleanT, std::string>) {
        return "string";
    }

    else if constexpr (std::is_same_v<CleanT, std::string_view>) {
        return "string_view";
    }
    else if constexpr (std::is_same_v<CleanT, std::unordered_map<std::string, std::vector<streamEntry>>>) {
        return "stream";
    }
    else {
        constexpr std::string_view sample = raw_name<void>();
        constexpr std::size_t prefix_len = sample.find("void");
        constexpr std::size_t suffix_len = sample.size() - prefix_len - 4;

        constexpr std::string_view name = raw_name<T>();
        return name.substr(prefix_len, name.size() - prefix_len - suffix_len);
    }
}

std::string parse_command(const std::string& requestToParse) {
    std::string pong = "+PONG\r\n";
    std::string delimiter{"\r\n"};

    std::vector<std::string> allParts;
    for (auto part : requestToParse | std::views::split(delimiter)) {
        allParts.emplace_back(part.begin(), part.end());
    }

    if (allParts.size() < 3) {
        return pong;
    }

    std::string cmd = allParts[2];
    std::ranges::transform(cmd, cmd.begin(), [](unsigned char c) {return std::toupper(c);});

    if (cmd == "ECHO" && allParts.size() >= 5) {
        std::string msg = allParts[4];
        return "$" + std::to_string(msg.size()) + delimiter + msg + delimiter;
    }

    if (cmd == "SET" && allParts.size() >= 5) {
        std::string key = allParts[4];
        std::string val = allParts[6];
        TimePoint tmStmp = TimePoint::max();
        if (allParts.size() >= 10) {
            auto flag = allParts[8];
            std::ranges::transform(flag, flag.begin(), [](unsigned char c) {return std::toupper(c);});
            if (flag == "PX") {
                tmStmp = std::chrono::system_clock::now() + std::chrono::milliseconds(std::stoi(allParts[10]));
            }
        }
        allKeys.insert({ key,{ val,tmStmp } });
        return "+OK\r\n";
    }

    if (cmd == "GET" && allParts.size() >= 5) {
        std::string key = allParts[4];
        auto now = std::chrono::system_clock::now();
        if (allKeys.count(key)) {
            auto val = allKeys.at(key);
            if (now <= val.second) {
                return "$" + std::to_string(val.first.size()) + delimiter + val.first + delimiter;
            }
        }
            return "$-1\r\n";
    }

    if (cmd == "TYPE" && allParts.size() >= 5) {
        auto key = allParts[4];
        if (allKeys.count(key)) {
            auto val = allKeys.at(key);
            std::string typeName(type_name<decltype(val.first)>());
            return "+" + typeName + delimiter;
        }
        else if (allStreams.count(key)) {
            std::string typeName(type_name<decltype(allStreams)>());
            return "+" + typeName + delimiter;
        }
        return "+none\r\n";
    }

    if (cmd == "XADD" && allParts.size() >= 5) {
        auto strKey = allParts[4];
        //streamId streamId = {};
        std::string strId = allParts[6];
        streamVal strVal = {allParts[8],allParts[10]};
        std::vector<streamVal> strVec;
        strVec.emplace_back(strVal);
        allStreams[strKey].push_back({strId,strVec});

        return "$" + std::to_string(strId.size()) + delimiter + strId + delimiter;
    }

    return pong;

    
}

void handleClient(int client_fd, sockaddr_in client_addr) {
    char buffer[1024];
    const std::string pong = "+PONG\r\n";

    while (true) {
        ssize_t bytes = recv(client_fd, buffer, sizeof(buffer), 0);
        if (bytes < 0) {
            std::cerr << "recv failed\n";
            break;
        }
        if (bytes == 0) {
            std::cout << "Client disconnected\n";
            break;
        }

        std::string requestToParse(buffer, bytes);
        auto resultStr = parse_command(requestToParse);
        send(client_fd, resultStr.c_str(), resultStr.size(), 0);
    }

    std::cout << "Client connected from IP: "
        << inet_ntoa(client_addr.sin_addr)
        << ", Port: " << ntohs(client_addr.sin_port)
        << "\n";

    close(client_fd);
}

int main(int argc, char **argv) {
  // Flush after every std::cout / std::cerr
  std::cout << std::unitbuf;
  std::cerr << std::unitbuf;
  
  int server_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (server_fd < 0) {
   std::cerr << "Failed to create server socket\n";
   return 1;
  }
  
  // Since the tester restarts your program quite often, setting SO_REUSEADDR
  // ensures that we don't run into 'Address already in use' errors
  int reuse = 1;
  if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
    std::cerr << "setsockopt failed\n";
    return 1;
  }
  
  struct sockaddr_in server_addr;
  server_addr.sin_family = AF_INET;
  server_addr.sin_addr.s_addr = INADDR_ANY;
  server_addr.sin_port = htons(6379);
  
  if (bind(server_fd, (struct sockaddr *) &server_addr, sizeof(server_addr)) != 0) {
    std::cerr << "Failed to bind to port 6379\n";
    return 1;
  }
  
  int connection_backlog = 5;
  if (listen(server_fd, connection_backlog) != 0) {
    std::cerr << "listen failed\n";
    return 1;
  }
  
  struct sockaddr_in client_addr;
  int client_addr_len = sizeof(client_addr);
  std::cout << "Waiting for a client to connect...\n";

  while (true) {
      int client_fd = accept(server_fd, (struct sockaddr*)&client_addr, (socklen_t*)&client_addr_len);
      if (client_fd < 0) {
          std::cerr << "accept failed\n";
          return 1;
      }
      std::cout << "Client connected\n";




      std::jthread jt{ handleClient, client_fd, client_addr };
      jt.detach();
      //// You can use print statements as follows for debugging, they'll be visible when running tests.
      //std::cout << "Logs from your program will appear here!\n";

      //// Uncomment the code below to pass the first stage
      // 
      // accept(server_fd, (struct sockaddr *) &client_addr, (socklen_t *) &client_addr_len);



  }
  close(server_fd);


  return 0;

}
