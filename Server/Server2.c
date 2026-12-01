#include "Server2.h"
//#include "DAC7715.h"
#include <signal.h>
#include <iostream>
#include <string>
#include <stdio.h>
#include <time.h>
#include <fstream>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <chrono>
#include <queue>
#include <vector>
#include <cstring>
#include <limits>
#include <cmath>
#include <stdexcept>
#include <thread>
#include <regex>
#include <ifaddrs.h>
#include <net/if.h>
#include <curl/curl.h>
//#include "xml.hpp"


template <typename... Args>
static void writeDACLog(const char* format, Args... args)
{
    FILE* log = fopen("/home/pi/logfiles/servDAC.log", "a");
    if (!log) {
        perror("Could not open servDAC.log");
        return;
    }

    if (fprintf(log, format, args...) < 0) {
        perror("Could not write to servDAC.log");
    }
    if (fclose(log) == EOF) {
        perror("Could not close servDAC.log after writing");
    }
}

// Get current date/time, format is YYYY-MM-DD.HH:mm:ss
const std::string currentDateTime() {
    time_t     now = time(0);
    struct tm  tstruct;
    char       buf[80];
    tstruct = *localtime(&now);
    // Visit http://en.cppreference.com/w/cpp/chrono/c/strftime
    // for more information about date/time format
    strftime(buf, sizeof(buf), "%Y-%m-%d.%X", &tstruct);
    
    return buf;
}

static volatile sig_atomic_t stopping = 0;

static void signal_callback_handler(int)
{
    stopping = 1;
}

static std::string localIPv4Addresses()
{
    ifaddrs* interfaces = nullptr;
    if (getifaddrs(&interfaces) != 0) return "unavailable";

    std::string addresses;
    for (const ifaddrs* interface = interfaces; interface; interface = interface->ifa_next) {
        if (!interface->ifa_addr || interface->ifa_addr->sa_family != AF_INET ||
            !(interface->ifa_flags & IFF_UP) || (interface->ifa_flags & IFF_LOOPBACK)) continue;

        const auto* address = reinterpret_cast<const sockaddr_in*>(interface->ifa_addr);
        char ip[INET_ADDRSTRLEN];
        if (!inet_ntop(AF_INET, &address->sin_addr, ip, sizeof(ip))) continue;
        if (!addresses.empty()) addresses += ", ";
        addresses += ip;
    }
    freeifaddrs(interfaces);
    return addresses.empty() ? "unavailable" : addresses;
}

static size_t collectSlackResponse(char* data, size_t size, size_t count, void* context)
{
    auto& response = *static_cast<std::string*>(context);
    const size_t bytes = size * count;
    if (bytes > 65536 - response.size()) return 0;
    response.append(data, bytes);
    return bytes;
}

static void sendSlackStartupDM(const std::string& token, const std::string& user, unsigned port)
{
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        fprintf(stderr, "Slack startup DM could not initialize libcurl\n");
        return;
    }

    bool sent = false;
    CURL* curl = curl_easy_init();
    if (curl) {
        char hostname[256] = {};
        if (gethostname(hostname, sizeof(hostname) - 1) != 0) strcpy(hostname, "unknown host");
        const std::string message = std::string("servSteerer2026 started on ") + hostname +
            ". IPv4: " + localIPv4Addresses() + ". TCP port: " + std::to_string(port) + ".";

        const std::string authorization = "Authorization: Bearer " + token;
        curl_slist* headers = curl_slist_append(nullptr, authorization.c_str());
        char* channel = curl_easy_escape(curl, user.c_str(), 0);
        char* text = curl_easy_escape(curl, message.c_str(), 0);
        if (headers && channel && text) {
            const std::string form = std::string("channel=") + channel + "&text=" + text + "&mrkdwn=false";
            std::string response;
            curl_easy_setopt(curl, CURLOPT_URL, "https://slack.com/api/chat.postMessage");
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, form.c_str());
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 3000L);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 8000L);
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collectSlackResponse);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
            const CURLcode result = curl_easy_perform(curl);
            if (result == CURLE_OK) {
                sent = std::regex_search(response, std::regex(R"slack(^\s*\{\s*"ok"\s*:\s*true\s*[,}])slack"));
            } else {
                fprintf(stderr, "Slack startup DM request failed (%s)\n", curl_easy_strerror(result));
            }
        }
        curl_free(channel);
        curl_free(text);
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
    }
    curl_global_cleanup();
    fprintf(stderr, "Slack startup DM %s\n", sent ? "sent" : "was not confirmed");
}

static std::thread startSlackAnnouncement(unsigned port)
{
    const char* token = getenv("STEERER_SLACK_BOT_TOKEN");
    const char* user = getenv("STEERER_SLACK_USER_ID");
    if ((!token || !*token) && (!user || !*user)) return {};
    if (!token || !*token || !user || !*user || strpbrk(token, "\r\n")) {
        fprintf(stderr, "Slack startup DM requires a bot token and recipient user ID\n");
        return {};
    }

    try {
        return std::thread(sendSlackStartupDM, std::string(token), std::string(user), port);
    } catch (const std::system_error& error) {
        fprintf(stderr, "Could not start Slack announcement worker (%s)\n", error.what());
        return {};
    }
}

void calDAC(int nDAC, int ch){
    int steps = 6554;
    double reads[steps], sets[steps];
    double stepSize = 2.0/steps;
    double xAve=0, yAve=0;
    double xSum=0, ySum=0, xxSum=0, xySum=0;
    AD5754::calib thisCalib;
    
    int ADC_ch = (myXML.get_readback_channel_from_xml(nDAC, ch));
    
    if(ADC_ch != -1){
        printf("We will calibrate DAC%i ch%i, using ADC ch%i\n", nDAC, ch, ADC_ch);
        
        for(int i=0; i<steps; i++) sets[i] = (double)i*stepSize - 1.0;
        
        for(int i=0; i<steps; i++){
            myDAC.prepareToSetDAC();
            myDAC.setDAC(ch, sets[i]);
            myDAC.latchDAC();
            usleep(1000);
            reads[i] = myADC.readADC(ADC_ch);
        }
        
        for(int i=0; i<steps; i++){
            xSum += sets[i];
            ySum += reads[i];
        }
        xAve = xSum/(double)steps;
        yAve = ySum/(double)steps;
        
        for(int i=0; i<steps; i++){
            xxSum += (sets[i]-xAve)*(sets[i]-xAve);
            xySum += (sets[i]-xAve)*(reads[i]-yAve);
        }
        thisCalib.m = xySum/xxSum;
        thisCalib.b = yAve - xAve*thisCalib.m;
        
        printf("Calibration ch%i: V = %0.3f*CODE + %0.3f\n", ch, thisCalib.m, thisCalib.b);
        myXML.set_gain_from_xml(nDAC, ch, thisCalib.m);
        myXML.set_offset_from_xml(nDAC, ch, thisCalib.b);
        myXML.write();
    }
    else printf("Calibration of DAC%i ch%i not possible -- not ADC defined!\n", nDAC, ch);
}


using RequestClock = std::chrono::steady_clock;
static const auto clientTimeout = std::chrono::seconds(10);
static const size_t maxClients = 128;
static constexpr size_t adcSampleCount = 1000;

struct ClientRequest {
    explicit ClientRequest(int socket)
        : socket(socket), deadline(RequestClock::now() + clientTimeout) {}

    int socket;
    RequestClock::time_point deadline;
    unsigned char input[16] = {};
    std::vector<unsigned char> output;
    size_t received = 0;
    size_t cursor = 0;
    size_t sent = 0;
    bool executed = false;
    bool finished = false;

    // The event loop validates that the whole command is present first.
    template <typename T>
    void read(T& value)
    {
        memcpy(&value, input + cursor, sizeof(value));
        cursor += sizeof(value);
    }

    template <typename T>
    void reply(const T& value)
    {
        const size_t offset = output.size();
        output.resize(offset + sizeof(value));
        memcpy(output.data() + offset, &value, sizeof(value));
    }
};

// Return zero for an incomplete header and -1 for an unknown command.
static int requestSize(const ClientRequest& request)
{
    const unsigned char* bytes = request.input;
    if (request.received == 0) return 0;
    switch (bytes[0]) {
        case 'L': return 1;
        case 'R': return 2;
        case 'W': return 4;
        case 'G':
            if (request.received < 2) return 0;
            if (bytes[1] == 'r') return 2;
            if (bytes[1] == 'w') return 4;
            return -1;
        case 'D':
            if (request.received < 3) return 0;
            switch (bytes[1]) {
                case 'C':
                    if (bytes[2] == 'r' || bytes[2] == 'c') return 4;
                    if (bytes[2] == 'w') return 8;
                    return -1;
                case 'n':
                    if (bytes[2] == 'r') return 3;
                    if (bytes[2] == 'w') return 4;
                    return -1;
                case 'A':
                    if (bytes[2] == 'r') return 3;
                    if (bytes[2] == 'w' || bytes[2] == 'g' || bytes[2] == 'q' || bytes[2] == 's') return 4;
                    if (bytes[2] == 'm') return 5;
                    if (bytes[2] == 'c') return 12;
                    return -1;
                case 'G':
                    if (bytes[2] == 'r') return 3;
                    if (bytes[2] == 'w') return 16;
                    return -1;
                default: return -1;
            }
        default: return -1;
    }
}

static void executeRequest(ClientRequest&, AD5754&, LTC1856&, GPIO&);

static void serveRequests(AD5754& dac, LTC1856& adc, GPIO& gpio)
{
    std::vector<ClientRequest> clients;
    std::vector<pollfd> watched;
    clients.reserve(maxClients);
    watched.reserve(maxClients + 1);

    int flags = fcntl(servSock, F_GETFL);
    if (flags == -1 || fcntl(servSock, F_SETFL, flags | O_NONBLOCK) == -1) {
        perror("Could not set listening socket nonblocking");
        return;
    }

    while (!stopping) {
        watched.clear();
        watched.push_back({servSock, static_cast<short>(clients.size() < maxClients ? POLLIN : 0), 0});
        for (const auto& client : clients) {
            watched.push_back({client.socket, static_cast<short>(client.executed ? POLLOUT : POLLIN), 0});
        }

        if (poll(watched.data(), watched.size(), 1000) < 0) {
            if (errno == EINTR) continue;
            perror("poll");
            break;
        }
        if (stopping) break;
        if (watched[0].revents & (POLLERR | POLLHUP | POLLNVAL)) break;

        std::queue<size_t> ready;
        const auto now = RequestClock::now();
        for (size_t i = 0; i < clients.size(); ++i) {
            auto& client = clients[i];
            const short events = watched[i + 1].revents;
            if (now >= client.deadline || (events & (POLLERR | POLLNVAL))) {
                client.finished = true;
                continue;
            }
            if (client.executed) {
                if (!(events & (POLLOUT | POLLHUP))) continue;
                const ssize_t count = send(client.socket, client.output.data() + client.sent,
                                           client.output.size() - client.sent, MSG_DONTWAIT);
                if (count > 0) client.sent += count;
                client.finished = client.sent == client.output.size() ||
                    (count < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR);
                continue;
            }
            if (!(events & (POLLIN | POLLHUP))) continue;
            const ssize_t count = recv(client.socket, client.input + client.received,
                                       sizeof(client.input) - client.received, MSG_DONTWAIT);
            if (count <= 0) {
                client.finished = count == 0 ||
                    (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR);
                continue;
            }
            client.received += count;
            const int expected = requestSize(client);
            if (expected < 0) client.finished = true;
            if (expected > 0 && client.received >= static_cast<size_t>(expected)) ready.push(i);
        }

        // Only complete requests enter this FIFO. All hardware access occurs here.
        while (!ready.empty() && !stopping) {
            auto& client = clients[ready.front()];
            ready.pop();
            executeRequest(client, dac, adc, gpio);
            client.executed = true;
            client.finished = client.output.empty();
            client.deadline = RequestClock::now() + clientTimeout;
        }

        for (auto client = clients.begin(); client != clients.end();) {
            if (client->finished) {
                close(client->socket);
                client = clients.erase(client);
            } else {
                ++client;
            }
        }

        if (!stopping && (watched[0].revents & POLLIN)) {
            const int socket = accept(servSock, nullptr, nullptr);
            if (socket >= 0) {
                clients.emplace_back(socket);
            } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR &&
                       errno != ECONNABORTED) {
                perror("accept");
                break;
            }
        }
    }

    for (const auto& client : clients) close(client.socket);
}

int main(void){
    signal(SIGINT, signal_callback_handler);
    signal(SIGPIPE, SIG_IGN);
    
    //*********************************************/
    //        initialize log file
    //*********************************************/
    writeDACLog("%s starting system\n", currentDateTime().c_str());

    //*********************************************/
    //        initialize xml system
    //        Will create template xml file if needed
    //*********************************************/
    //    xml myXML("/home/pi/logfiles/DAC.xml");
    myXML.print(std::cout);
    
    
    //*********************************************/
    //        initialize server
    //*********************************************/
    
    printf("initializing server\n");
    
    //Create a socket for server
    if((servSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)) < 0){
        printf("Failed to initialize server socket!\n");
        return -1;
    }
    
    //Construct Local address structure
    struct sockaddr_in servAddr;
    memset(&servAddr, 0, sizeof(servAddr));
    servAddr.sin_addr.s_addr = htonl(INADDR_ANY);
    servAddr.sin_port = htons(5001);
    
    //Bind to local address
    if(bind(servSock, (struct sockaddr*) &servAddr, sizeof(servAddr)) < 0){
        printf("Unable to bind to local address!\n");
        return -1;
    }
    
    //Mark the socket so it will listen for incoming connections
    if(listen(servSock, MAXPENDING) < 0){
        printf("Failed to begin listening!\n");
        return -1;
    }
    
    //*********************************************/
    //        initialize GPIO class
    //*********************************************/
    GPIO myGPIO;
    
    //*********************************************/
    //        initialize ADC
    //*********************************************/
    LTC1856 myADC;
    
    //*********************************************/
    //        initialize DAC
    //        DAC values are stored as V*100
    //*********************************************/
    printf("starting DAC system \n");
    AD5754 myDAC;
    
    //numberOfDACs = 1;
    numberOfDACs = myDAC.get_nmr_of_dacs_from_xml();
    printf("We should have %i DACs\n", numberOfDACs);
    scale = (float **)malloc(numberOfDACs * sizeof(float *));
    offset = (float **)malloc(numberOfDACs * sizeof(float *));
    DAC = (float **)malloc(numberOfDACs * sizeof(float *));
    for(int i=0; i<numberOfDACs; i++){
        scale[i] = (float *)malloc(4 * sizeof(float));
        offset[i] = (float *)malloc(4 * sizeof(float));
        DAC[i] = (float *)malloc(4 * sizeof(float));
    }
    
    for(int dac=0; dac<numberOfDACs; dac++) for(int ch=0; ch<4; ch++){
        scale[dac][ch] = myXML.get_gain_from_xml(dac, ch);
        offset[dac][ch] = myXML.get_offset_from_xml(dac, ch);
        DAC[dac][ch] = myXML.get_val_from_xml(dac, ch);
        printf("DAC%i ch%i, with g=%0.2f, V0=%0.2f, will output %0.2f V\n", dac, ch, scale[0][ch], offset[0][ch], DAC[0][ch]);
    }
    setDAC(myDAC);
    
    auto announcement = startSlackAnnouncement(ntohs(servAddr.sin_port));
    serveRequests(myDAC, myADC, myGPIO);
    close(servSock);
    if (announcement.joinable()) announcement.join();
    return 0;
}

static void executeRequest(ClientRequest& request, AD5754& myDAC, LTC1856& myADC, GPIO& myGPIO)
{
    char rw;
    request.read(rw);
    uint8_t rch; //16*nDAC + ch
    uint8_t ch, nDAC;
    int16_t setVal;
    
    switch(rw){
        case 'L':
            request.reply(static_cast<uint8_t>(42));
            break;

        case 'R':
            request.read(rch);
            nDAC = rch/16;
            ch = rch - 16*nDAC;
            printf("Request to read ch%i of DAC#%i, ", ch, nDAC);
            if( !(nDAC < numberOfDACs) || nDAC < 0 || ch >3 || ch < 0){
                printf("Error: `read channel' out of range: %i[%i]\n", nDAC, ch);
            }
            else{
                int ADC_ch = (myXML.get_readback_channel_from_xml(nDAC, ch));
                if (ADC_ch != -1) {
                    const auto adcChannel = static_cast<uint8_t>(ADC_ch);
                    constexpr int samples = 100;
                    double rawMean = 0;
                    try {
                        // The converter returns the previously selected channel.
                        myADC.getADC_Code(adcChannel);
                        for (int sample = 0; sample < samples; ++sample) {
                            const auto code = static_cast<int16_t>(myADC.getADC_Code(adcChannel));
                            const double rawVolts = myADC.codeToFloat(code);
                            rawMean += (rawVolts - rawMean) / (sample + 1);
                        }
                    } catch (const std::runtime_error& error) {
                        fprintf(stderr, "ADC channel %d readback failed: %s\n", ADC_ch, error.what());
                        break;
                    }
                    const auto calibration = myADC.getCalibration(adcChannel);
                    const double volts = calibration.m * rawMean + calibration.b;
                    const double centivolts = std::round(100 * volts);
                    if (!std::isfinite(centivolts) ||
                        centivolts < std::numeric_limits<int16_t>::min() ||
                        centivolts > std::numeric_limits<int16_t>::max()) {
                        fprintf(stderr, "ADC channel %d readback cannot be encoded: %g V\n", ADC_ch, volts);
                        break;
                    }
                    printf("whose measured value is %0.4f\n", volts);
                    request.reply(htons(static_cast<uint16_t>(static_cast<int16_t>(centivolts))));
                }
                else{
                    setVal = 100*DAC[nDAC][ch];
                    printf("whose value should be %0.2f\n", (float)setVal/100);
                    setVal = htons(setVal);
                    request.reply(setVal);
                }
            }
            break; // end of read DAC
            
        case 'W':
            request.read(rch);
            nDAC = rch/16;
            ch = rch - 16*nDAC;
            printf("Request to write DAC%i, ch%i ", nDAC, ch);
            request.read(setVal);
            setVal = ntohs(setVal);
            if( !(nDAC < numberOfDACs) || nDAC < 0 || ch >3 || ch < 0){
                printf("Error: `write channel' out of range\n");
            }
            else{
                printf("to %i\n", setVal);
                DAC[nDAC][ch] = (float)setVal/100;
                myXML.set_val_from_xml(nDAC, ch, DAC[nDAC][ch]);
                setDAC(myDAC);
                
                myXML.write();
                
                writeDACLog("%s DAC%i/%i %0.2f V\n", currentDateTime().c_str(),
                            nDAC, ch, setVal / 100.0);
            }
            break; // end of write DAC
            
        case 'G': // set GPIOs
            char rwGPIO;
            request.read(rwGPIO);
            if('w' == rwGPIO){
                printf("I will change the GPIO state");
                request.read(rch);
                printf(" of GPIO%i ", rch);
                int8_t level;
                request.read(level);
                printf(" to %i\n", level);
                if(rch < 3 && rch >=0){
                    myGPIO.writeGPIO(rch, level);
                } else printf("GPIO channel out of range\n");
            }
            if('r' == rwGPIO){
                for(int i=0; i<3; i++){
                    uint8_t theGPIO_State = myGPIO.readGPIO(i);
                    request.reply(theGPIO_State);
                }
            }
            break; // end of set GPIOs
            
        case 'D': //Enter diagnostic mode
            printf("Entering diagnostic mode\n");
            
            char diagnostic;
            request.read(diagnostic);
            switch(diagnostic){
                    
                case 'C': //Calibration issues
                    printf("Entering Calibration mode\n");
                    char command;
                    request.read(command);
                    
                    switch(command){
                            
                        case 'r': //Read the calibration for a DAC channel
                            request.read(rch);
                            nDAC = rch/16;
                            ch = rch - 16*nDAC;
                            printf("Request to read ch%i of DAC#%i, ", ch, nDAC);
                            if( !(nDAC < numberOfDACs) || nDAC < 0 || ch >3 || ch < 0){
                                printf("Error: `read channel' out of range: %i[%i]\n", nDAC, ch);
                            }
                            else{
                                int16_t gainVal = scale[nDAC][ch]*1000;
                                int16_t offsetVal = offset[nDAC][ch]*1000;
                                printf("whose gain is %0.3f, and offset is %0.3f\n", (float)gainVal/1000, (float)offsetVal/1000);
                                gainVal = htons(gainVal);
                                offsetVal = htons(offsetVal);
                                request.reply(gainVal);
                                request.reply(offsetVal);
                            }
                            break; //end of read
                            
                        case 'w': //Write a new calibration for a DAC channel
                            int16_t gainVal;
                            int16_t offsetVal;
                            request.read(rch);
                            nDAC = rch/16;
                            ch = rch - 16*nDAC;
                            printf("Request to change calibration of DAC%i, ch%i ", nDAC, ch);
                            request.read(gainVal);
                            gainVal = ntohs(gainVal);
                            request.read(offsetVal);
                            offsetVal = ntohs(offsetVal);
                            if( !(nDAC < numberOfDACs) || nDAC < 0 || ch >3 || ch < 0){
                                printf("Error: `write channel' out of range\n");
                                printf("I think we have %i DACs\n", numberOfDACs);
                            }
                            else{
                                printf("to m = %0.2f & ", (float)gainVal/1000.0);
                                scale[nDAC][ch] = (float)gainVal/1000.0;
                                myXML.set_gain_from_xml(nDAC, ch, scale[nDAC][ch]);
                                
                                printf("b = %0.2f\n", (float)offsetVal/1000.0);
                                offset[nDAC][ch] = (float)offsetVal/1000.0;
                                myXML.set_offset_from_xml(nDAC, ch, offset[nDAC][ch]);
                                
                                setDAC(myDAC);
                                
                                myXML.write();
                                
                                const auto timestamp = currentDateTime();
                                writeDACLog("%s scale%i/%i %0.3f\n%s offset%i/%i %0.3f\n",
                                            timestamp.c_str(), nDAC, ch, gainVal / 1000.0,
                                            timestamp.c_str(), nDAC, ch, offsetVal / 1000.0);
                            }
                            break; //end of write
                            
                        case 'c': //Make a calibration
                            if(myXML.get_use_ADC_from_xml()){
                                request.read(rch);
                                nDAC = rch/16;
                                ch = rch - 16*nDAC;
                                printf("Request to make self-calibration of DAC%i/ch%i\n", nDAC, ch);
                                calDAC(nDAC, ch);
                            }
                            else printf("Request for self calibration denied: no ADC setup\n");
                            break; //end of self calibration
                            
                    }
                    break; //End of calibration commands
                    
                case 'n': //set or retrieve the number of DAC in use
                    char rwNumDAC;
                    printf("Entering DAC number setting mode\n");
                    request.read(rwNumDAC);
                    switch(rwNumDAC){
                            
                        case 'r':
                            int8_t oldNumDAC;
                            oldNumDAC = numberOfDACs;
                            request.reply(oldNumDAC);
                            break; //end of readback session
                            
                        case 'w':
                            for(int i=0; i<numberOfDACs; i++){
                                free(scale[i]);
                                free(offset[i]);
                                free(DAC[i]);
                            }
                            free(scale);
                            free(offset);
                            free(DAC);
                            
                            int8_t newNumDAC;
                            request.read(newNumDAC);
                            printf("We now should have %i DACs\n", newNumDAC);
                            
                            numberOfDACs = newNumDAC;
                            myDAC.set_nmr_of_dacs_from_xml(newNumDAC);
                            printf("We now have %i DACs\n", numberOfDACs);
                            scale = (float **)malloc(numberOfDACs * sizeof(float *));
                            offset = (float **)malloc(numberOfDACs * sizeof(float *));
                            DAC = (float **)malloc(numberOfDACs * sizeof(float *));
                            for(int i=0; i<numberOfDACs; i++){
                                scale[i] = (float *)malloc(4 * sizeof(float));
                                offset[i] = (float *)malloc(4 * sizeof(float));
                                DAC[i] = (float *)malloc(4 * sizeof(float));
                            }
                            
                            for(int dac=0; dac<numberOfDACs; dac++) for(int ch=0; ch<4; ch++){
                                scale[dac][ch] = myXML.get_gain_from_xml(dac, ch);
                                offset[dac][ch] = myXML.get_offset_from_xml(dac, ch);
                                DAC[dac][ch] = myXML.get_val_from_xml(dac, ch);
                                printf("DAC%i ch%i, with g=%0.2f, V0=%0.2f, will output %0.2f V\n", dac, ch, scale[0][ch], offset[0][ch], DAC[0][ch]);
                            }
                            break; //end of write session
                    }
                    break; //end of number of DAC session
                    
                case 'A'://Setup ADC usage
                    int8_t useADC;
                    request.read(command);
                    if (command == 's') {
                        uint8_t channel;
                        request.read(channel);
                        if (channel >= 8) break;
                        const auto calibration = myADC.getCalibration(channel);
                        request.output.reserve(adcSampleCount * 8);
                        RequestClock::time_point firstSample;
                        try {
                            // Clock in the selected channel before keeping any samples.
                            myADC.getADC_Code(channel);
                            for (size_t i = 0; i < adcSampleCount; ++i) {
                                RequestClock::time_point sampledAt;
                                const auto code = static_cast<int16_t>(myADC.getADC_Code(channel, &sampledAt));
                                if (i == 0) firstSample = sampledAt;
                                const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(sampledAt - firstSample);
                                const float volts = calibration.apply(myADC.codeToFloat(code));
                                if (!std::isfinite(volts)) throw std::runtime_error("ADC voltage is not finite");
                                uint32_t voltageBits;
                                std::memcpy(&voltageBits, &volts, sizeof(voltageBits));
                                request.reply(htonl(static_cast<uint32_t>(elapsed.count())));
                                request.reply(htonl(voltageBits));
                            }
                        } catch (const std::runtime_error& error) {
                            request.output.clear();
                            fprintf(stderr, "ADC digitization failed on channel %u: %s\n", static_cast<unsigned>(channel), error.what());
                        }
                        break;
                    }
                    if (command == 'g') {
                        uint8_t channel;
                        request.read(channel);
                        if (channel < 8) {
                            const auto coefficients = myADC.getCalibration(channel);
                            uint32_t gain, offset;
                            std::memcpy(&gain, &coefficients.m, sizeof(gain));
                            std::memcpy(&offset, &coefficients.b, sizeof(offset));
                            request.reply(htonl(gain));
                            request.reply(htonl(offset));
                        }
                        break;
                    }
                    if (command == 'q') {
                        uint8_t address;
                        request.read(address);
                        const int dac = address / 16;
                        const int channel = address % 16;
                        const int mapping = dac < numberOfDACs && channel < 4
                            ? myXML.get_adc_mapping(dac, channel) : -1;
                        request.reply(static_cast<int8_t>(mapping));
                        break;
                    }
                    if (command == 'c') {
                        static_assert(sizeof(float) == sizeof(uint32_t) && std::numeric_limits<float>::is_iec559,
                                      "ADC calibration requires IEEE 754 binary32");
                        uint8_t adcChannel;
                        uint32_t gain, offset;
                        request.read(adcChannel);
                        request.read(gain);
                        request.read(offset);
                        gain = ntohl(gain);
                        offset = ntohl(offset);
                        calib coefficients;
                        std::memcpy(&coefficients.m, &gain, sizeof(gain));
                        std::memcpy(&coefficients.b, &offset, sizeof(offset));
                        request.reply(static_cast<uint8_t>(myADC.setCalibration(adcChannel, coefficients)));
                        break;
                    }
                    if (command == 'm') {
                        uint8_t address, adcChannel;
                        request.read(address);
                        request.read(adcChannel);
                        const int dac = address / 16;
                        const int channel = address % 16;
                        const bool saved = dac < numberOfDACs && channel < 4 && adcChannel < 8 &&
                            myXML.set_readback_channel_from_xml(dac, channel, adcChannel);
                        request.reply(static_cast<uint8_t>(saved));
                        break;
                    }
                    useADC = myXML.get_use_ADC_from_xml();
                    printf("Setup ADC usage\n");
                    printf("Before modification, the ADC is turned ");
                    if(useADC) printf("ON\n");
                    else printf("OFF\n");
                    
                    switch(command){
                            
                        case 'r': //Retrieve the ADC settings
                            printf("ADC Setup readback requested\n");
                            request.reply(useADC);
                            //                            int16_t theGain =
                            break; //end of read session
                            
                        case 'w': //Set the ADC settings
                            printf("ADC Setup write requested\n");
                            request.read(useADC);
                            myXML.set_use_ADC_from_xml(useADC);
                            break; //end of write session
                    }
                    
                    break; //end of ADC Setup
                    
                case 'G': //GPIO issues
                    printf("Entering GPIO mode\n");
                    
                    request.read(command);
                    printf("I read %c\n", command);
                    int8_t val8;
                    AD5754::GPIO theDAC_GPIO;
                    switch(command){
                        case 'w': //Write new GPIO settings
                            
                            AD5754::GPIO theDAC_GPIO;
                            request.read(theDAC_GPIO.CLR);
                            request.read(theDAC_GPIO.LDAC);
                            request.read(theDAC_GPIO.SDI);
                            request.read(theDAC_GPIO.CLK);
                            request.read(theDAC_GPIO.SYNC);
                            
                            printf("The DAC has GPIO as follows: ");
                            printf("CLR: %i ", theDAC_GPIO.CLR);
                            printf("LDAC: %i ", theDAC_GPIO.LDAC);
                            printf("SDI: %i ", theDAC_GPIO.SDI);
                            printf("CLK: %i ", theDAC_GPIO.CLK);
                            printf("SYNC: %i\n", theDAC_GPIO.SYNC);
                            myDAC.setGPIO(theDAC_GPIO);
                            
                            int8_t aGPIO;
                            request.read(aGPIO);
                            myGPIO.assignGPIO(0, aGPIO);
                            request.read(aGPIO);
                            myGPIO.assignGPIO(1, aGPIO);
                            request.read(aGPIO);
                            myGPIO.assignGPIO(2, aGPIO);
                            
                            LTC1856::GPIO theADC_GPIO;
                            request.read(theADC_GPIO.CONVST);
                            request.read(theADC_GPIO.BUSY);
                            request.read(theADC_GPIO.SDI);
                            request.read(theADC_GPIO.SCK);
                            request.read(theADC_GPIO.SDO);
                            
                            printf("The ADC has GPIO as follows: ");
                            printf("CONVST: %i ", theADC_GPIO.CONVST);
                            printf("BUSY: %i ", theADC_GPIO.BUSY);
                            printf("SDI: %i ", theADC_GPIO.SDI);
                            printf("SCK: %i ", theADC_GPIO.SCK);
                            printf("SDO: %i\n", theADC_GPIO.SDO);
                            myADC.setGPIO(theADC_GPIO);
                            
                            break; // end of write new GPIO settings
                            
                        case 'r': //Retrieve the GPIO settings
                            
                            theDAC_GPIO = myDAC.getGPIO();
                            printf("The DAC has GPIO as follows: ");
                            printf("CLR: %i ", theDAC_GPIO.CLR);
                            printf("LDAC: %i ", theDAC_GPIO.LDAC);
                            printf("SDI: %i ", theDAC_GPIO.SDI);
                            printf("CLK: %i ", theDAC_GPIO.CLK);
                            printf("SYNC: %i\n", theDAC_GPIO.SYNC);
                            
                            theADC_GPIO = myADC.reportGPIO();
                            printf("The ADC has GPIO as follows: ");
                            printf("CONVST: %i ", theADC_GPIO.CONVST);
                            printf("BUSY: %i ", theADC_GPIO.BUSY);
                            printf("SDI: %i ", theADC_GPIO.SDI);
                            printf("SCK: %i ", theADC_GPIO.SCK);
                            printf("SDO: %i\n", theADC_GPIO.SDO);
                            
                            val8 = (int8_t)theDAC_GPIO.CLR;
                            request.reply(val8);
                            val8 = (int8_t)theDAC_GPIO.LDAC;
                            request.reply(val8);
                            val8 = (int8_t)theDAC_GPIO.SDI;
                            request.reply(val8);
                            val8 = (int8_t)theDAC_GPIO.CLK;
                            request.reply(val8);
                            val8 = (int8_t)theDAC_GPIO.SYNC;
                            request.reply(val8);
                            val8 = (int8_t)theADC_GPIO.CONVST;
                            request.reply(val8);
                            val8 = (int8_t)theADC_GPIO.BUSY;
                            request.reply(val8);
                            val8 = (int8_t)theADC_GPIO.SDI;
                            request.reply(val8);
                            val8 = (int8_t)theADC_GPIO.SCK;
                            request.reply(val8);
                            val8 = (int8_t)theADC_GPIO.SDO;
                            request.reply(val8);
                            for(int channel = 0; channel < 3; channel++){
                                val8 = (int8_t)myGPIO.get_gpio_from_xml(channel);
                                request.reply(val8);
                            }
                            
                            break; //end of read
                            
                    }
                    break; // end of GPIO mode
            }
            break;// end of Diagnostic mode
            
    }
}

void setDAC(AD5754& thisDAC){
    //********************************************
    //
    // Writes data to every channel of each DAC
    //
    //********************************************
    //    myDAC.init(SYNC, CLK, SDI, LDAC, CLR, numberOfDACs);
    
    printf("starting\n");
    
    thisDAC.prepareToSetDAC();
    for(int i=0; i<numberOfDACs; i++){
        //        printf("We have been requested %0.3f V\n", (float)DAC[i][0]/100.0);
        //        float vDAC = ((float)DAC[i][0]/100.0 - offset[i][0])/scale[i][0];
        printf("We have been requested %0.3f V\n", DAC[i][0]);
        float vDAC = (DAC[i][0] - offset[i][0])/scale[i][0];
        printf("We will now set DAC%i ch%i to %0.3fV\n",i, 0, vDAC);
        thisDAC.setDAC(0, vDAC);
    }
    thisDAC.latchDAC();
    
    thisDAC.prepareToSetDAC();
    for(int i=0; i<numberOfDACs; i++){
        printf("We have been requested %0.3f V\n", (float)DAC[i][1]);
        float vDAC = ((float)DAC[i][1] - offset[i][1])/scale[i][1];
        printf("We will now set DAC%i ch%i to %0.3fV\n",i, 1, vDAC);
        thisDAC.setDAC(1, vDAC);
    }
    thisDAC.latchDAC();
    
    thisDAC.prepareToSetDAC();
    for(int i=0; i<numberOfDACs; i++){
        printf("We have been requested %0.3f V\n", (float)DAC[i][2]);
        float vDAC = ((float)DAC[i][2] - offset[i][2])/scale[i][2];
        printf("We will now set DAC%i ch%i to %0.3fV\n",i, 2, vDAC);
        thisDAC.setDAC(2, vDAC);
    }
    thisDAC.latchDAC();
    
    thisDAC.prepareToSetDAC();
    for(int i=0; i<numberOfDACs; i++){
        printf("We have been requested %0.3f V\n", (float)DAC[i][3]);
        float vDAC = ((float)DAC[i][3] - offset[i][3])/scale[i][3];
        printf("We will now set DAC%i ch%i to %0.3fV\n",i, 3, vDAC);
        thisDAC.setDAC(3, vDAC);
    }
    thisDAC.latchDAC();
    
}
