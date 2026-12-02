#ifndef PROTOCOLHEADER_H
#define PROTOCOLHEADER_H

#include <QtGlobal>

// Учебный прикладной протокол MyProtocol (по образцу MAVLink).
//
// Кадр = заголовок (9 байт) + полезная нагрузка (len байт), little-endian:
//   magic   u8   0xA6 — стартовый маркер
//   version u8   версия протокола (1 — базовая, 2 — расширенная телеметрия)
//   len     u8   длина полезной нагрузки
//   seq     u16  порядковый номер (16 бит — потери считаются точнее, чем по 8-битному seq MAVLink)
//   sysid   u8   идентификатор отправителя
//   msgid   u8   тип сообщения
//   checksum u16 CRC-16/CCITT-FALSE по байтам заголовка без checksum + payload
#pragma pack(push, 1)
struct ProtocolHeader {
    quint8 magic;
    quint8 version;
    quint8 len;
    quint16 seq;
    quint8 sysid;
    quint8 msgid;
    quint16 checksum;
};
#pragma pack(pop)

static_assert(sizeof(ProtocolHeader) == 9, "ProtocolHeader must be packed to 9 bytes");

namespace MyProtocol {

constexpr quint8 MAGIC = 0xA6;
constexpr quint8 VERSION_1 = 1;
constexpr quint8 VERSION_2 = 2;
constexpr quint8 MAX_KNOWN_VERSION = 2;
constexpr int HEADER_SIZE = int(sizeof(ProtocolHeader));
constexpr int CRC_OFFSET = 7;          // checksum — последние 2 байта заголовка
constexpr quint8 GCS_SYSID = 255;

enum MsgId : quint8 {
    MSG_HEARTBEAT = 1,
    MSG_TELEMETRY = 2,
    MSG_COMMAND = 3,
    MSG_COMMAND_ACK = 4,
    MSG_REGISTRATION = 5     // CMD_REGISTRATION: НСУ сообщает борту свой адрес и порт
};

// Длина полезной нагрузки базовой версии (v1). Более длинные (v2+) допустимы:
// лишние байты в конце парсер v1 игнорирует.
constexpr int PAYLOAD_HEARTBEAT = 4;
constexpr int PAYLOAD_TELEMETRY_V1 = 32;
constexpr int PAYLOAD_TELEMETRY_V2 = 36;
constexpr int PAYLOAD_COMMAND = 8;
constexpr int PAYLOAD_COMMAND_ACK = 3;
constexpr int PAYLOAD_REGISTRATION = 7;

enum Command : quint16 {
    CMD_ARM = 1,
    CMD_DISARM = 2,
    CMD_TAKEOFF = 3,
    CMD_LAND = 4,
    CMD_RTL = 5,
    CMD_REQUEST_PARAMS = 10,   // некритичная команда
    CMD_REGISTRATION = 100     // подтверждение регистрации (только в ACK)
};

enum Result : quint8 {
    RESULT_ACCEPTED = 0,
    RESULT_DENIED = 1,
    RESULT_UNSUPPORTED = 2
};

// Состояние борта (передаётся в HEARTBEAT)
enum VehicleState : quint8 {
    VS_IDLE = 0,
    VS_ARMED = 1,
    VS_TAKEOFF = 2,
    VS_CRUISE = 3,
    VS_RTL = 4,
    VS_LAND = 5
};

enum HeartbeatFlags : quint8 {
    FLAG_SENSOR_FAULT = 0x01,
    FLAG_ARMED = 0x02
};

} // namespace MyProtocol

#endif // PROTOCOLHEADER_H
