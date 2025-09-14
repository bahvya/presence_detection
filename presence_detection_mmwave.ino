#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>

// ====== Wi-Fi & Authentication ======
const char* ssid = "Bhavya's M35";
const char* password = "getout123";
const char* http_username = "admin";
const char* http_password = "securepass123";

// ====== Pins ======
#define RX2_PIN 26
#define TX2_PIN 27
#define RELAY1_PIN 14
#define RELAY2_PIN 18
#define RELAY3_PIN 19
#define RELAY4_PIN 21
#define RELAY5_PIN 22
#define RELAY6_PIN 23

const int relayPins[] = {RELAY1_PIN, RELAY2_PIN, RELAY3_PIN, RELAY4_PIN, RELAY5_PIN, RELAY6_PIN};
const int numRelays = 6;

// ====== Relay State ======
bool relayStates[numRelays] = {false,false,false,false,false,false};
unsigned long relayManualTimers[numRelays] = {0,0,0,0,0,0};
const unsigned long manualTimeout = 20UL*60UL*1000UL; //20 min

// ====== mmWave Data ======
struct SensorData { bool presence=false; float distance=0.0; } sensorData;
const float triggerDistance = 200.0; // m
String sensorLine = "";

// ====== Web ======
WebServer server(80);
WebSocketsServer webSocket = WebSocketsServer(81);

// ====== HTML ======
const char* html PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <title>ESP32 mmWave Control</title>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <style>
    body {font-family:Arial;text-align:center;background:#f0f0f0;padding:20px;}
    h1 {color:#333;}
    .button{padding:15px 30px;font-size:18px;margin:10px;cursor:pointer;border:none;border-radius:5px;}
    .on{background:#4CAF50;color:white;}
    .off{background:#f44336;color:white;}
    #sensorData{font-size:20px;margin:20px;}
    .container{display:flex;flex-wrap:wrap;justify-content:center;}
  </style>
</head>
<body>
  <h1>ESP32 mmWave Appliance Control</h1>
  <div id="sensorData">Presence: --<br>Distance: -- m</div>
  <div class="container">
    <button id="relay1" class="button off" onclick="toggleRelay(1)">Appliance 1: OFF</button>
    <button id="relay2" class="button off" onclick="toggleRelay(2)">Appliance 2: OFF</button>
    <button id="relay3" class="button off" onclick="toggleRelay(3)">Appliance 3: OFF</button>
    <button id="relay4" class="button off" onclick="toggleRelay(4)">Appliance 4: OFF</button>
    <button id="relay5" class="button off" onclick="toggleRelay(5)">Appliance 5: OFF</button>
    <button id="relay6" class="button off" onclick="toggleRelay(6)">Appliance 6: OFF</button>
  </div>
  <script>
    const ws = new WebSocket('ws://' + location.hostname + ':81/');
    ws.onmessage = e=>{
      const d=JSON.parse(e.data);
      document.getElementById('sensorData').innerHTML=
        'Presence: ' + (d.presence?'Detected':'None') + '<br>Distance: ' + d.distance + ' m';
      for(let i=1;i<=6;i++){
        const b=document.getElementById('relay'+i);
        const st=d['relay'+i]?'ON':'OFF';
        b.innerText='Appliance '+i+': '+st;
        b.className='button '+(st==='ON'?'on':'off');
      }
    };
    function toggleRelay(r){
      fetch('/toggle?relay='+r,{headers:{'Authorization':'Basic '+btoa('admin:securepass123')}})
      .then(r=>r.text()).then(st=>{
        const btn=document.getElementById('relay'+r);
        const s=st==='1'?'ON':'OFF';
        btn.innerText='Appliance '+r+': '+s;
        btn.className='button '+(s==='ON'?'on':'off');
      });
    }
  </script>
</body>
</html>
)rawliteral";

// ====== Setup ======
void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, RX2_PIN, TX2_PIN);

  for(int i=0;i<numRelays;i++){ pinMode(relayPins[i],OUTPUT); digitalWrite(relayPins[i],HIGH); }

  WiFi.begin(ssid,password);
  Serial.print("Connecting");
  unsigned long start=millis();
  while(WiFi.status()!=WL_CONNECTED && millis()-start<30000){ delay(500); Serial.print("."); }
  Serial.println(WiFi.status()==WL_CONNECTED ? "\nConnected! IP: "+WiFi.localIP().toString() : "\nWiFi Failed");

  server.on("/",[](){ if(!server.authenticate(http_username,http_password)) return server.requestAuthentication(); server.send_P(200,"text/html",html);});
  server.on("/toggle",handleToggle);
  server.begin();
  webSocket.begin();
  webSocket.onEvent(webSocketEvent);
}

// ====== Loop ======
void loop() {
  server.handleClient();
  webSocket.loop();
  readSensorData();
  updateRelaysBasedOnPresence();

  // Build JSON
  String json = String("{\"presence\":") + (sensorData.presence?"true":"false")
              + ",\"distance\":" + String(sensorData.distance,1);
  for(int i=0;i<numRelays;i++){
    json += ",\"relay"+String(i+1)+"\":" + (relayStates[i]?"true":"false");
  }
  json += "}";
  webSocket.broadcastTXT(json);
}

// ====== Toggle Handler ======
void handleToggle(){
  if(!server.authenticate(http_username,http_password)) return server.requestAuthentication();
  int r=server.arg("relay").toInt();
  if(r>=1 && r<=numRelays){
    relayStates[r-1]=!relayStates[r-1];
    digitalWrite(relayPins[r-1], relayStates[r-1]?LOW:HIGH);
    relayManualTimers[r-1]=relayStates[r-1]?millis():0;
    server.send(200,"text/plain",relayStates[r-1]?"1":"0");
  } else server.send(400,"text/plain","Invalid relay");
}

// ====== WebSocket Event ======
void webSocketEvent(uint8_t num,WStype_t type,uint8_t *payload,size_t length){
  if(type==WStype_CONNECTED) Serial.printf("Client[%u] connected\n",num);
  else if(type==WStype_DISCONNECTED) Serial.printf("Client[%u] disconnected\n",num);
}

// ====== Read Sensor ======
void readSensorData(){
  while(Serial2.available()){
    char c=Serial2.read();
    if(c=='\n'||c=='\r'){
      if(sensorLine.length()>0){
        Serial.println("Sensor Line: "+sensorLine);
        if(sensorLine.startsWith("Range")){
          int idx=sensorLine.indexOf(' ');
          if(idx!=-1){
            float d=sensorLine.substring(idx+1).toFloat();
            sensorData.distance=d;
            sensorData.presence=true;
          }
        } else if(sensorLine=="N"){ sensorData.presence=false; sensorData.distance=0.0; }
        else if(sensorLine=="ON"){ sensorData.presence=true; }
        sensorLine="";
      }
    } else sensorLine+=c;
  }
}

// ====== Relay Logic ======
void updateRelaysBasedOnPresence(){
  bool withinRange = sensorData.presence && sensorData.distance>0 && sensorData.distance<=triggerDistance;
  for(int i=0;i<numRelays;i++){
    if(relayManualTimers[i]>0 && millis()-relayManualTimers[i]<manualTimeout) continue;
    relayStates[i]=withinRange;
    digitalWrite(relayPins[i], withinRange?LOW:HIGH);
  }
}
