#pragma once
namespace config {
constexpr char owner[] = "";
constexpr char apn[] = "internet";
constexpr char client[] = "";
constexpr char user[] = "";
constexpr char password[] = "";
constexpr char host[] = "mqtts://dev.rightech.io:8883";
constexpr char base[] = "webasto/box01/";
constexpr bool mqtt = client[0] && user[0] && password[0];
}
