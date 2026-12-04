class DeviceStatus {
  final bool doorOpen;
  final bool buzzerActive;
  final String streamUrl;
  final int lastSeen;

  const DeviceStatus({
    required this.doorOpen,
    required this.buzzerActive,
    required this.streamUrl,
    required this.lastSeen,
  });

  factory DeviceStatus.fromMap(Map<dynamic, dynamic>? map) {
    if (map == null) {
      return const DeviceStatus(
        doorOpen: false,
        buzzerActive: false,
        streamUrl: '',
        lastSeen: 0,
      );
    }
    return DeviceStatus(
      doorOpen: map['door_open'] == true,
      buzzerActive: map['buzzer_active'] == true,
      streamUrl: (map['stream_url'] ?? '').toString(),
      lastSeen: (map['last_seen'] is int) ? map['last_seen'] as int : 0,
    );
  }
}

class DeviceControl {
  final bool armed;
  final bool buzzerCmd;

  const DeviceControl({
    required this.armed,
    required this.buzzerCmd,
  });

  factory DeviceControl.fromMap(Map<dynamic, dynamic>? map) {
    if (map == null) {
      return const DeviceControl(armed: true, buzzerCmd: false);
    }
    return DeviceControl(
      armed: map['armed'] != false,
      buzzerCmd: map['buzzer_cmd'] == true,
    );
  }
}

class DoorAlert {
  final String id;
  final int timestamp;
  final String message;
  final String imageUrl;

  const DoorAlert({
    required this.id,
    required this.timestamp,
    required this.message,
    required this.imageUrl,
  });

  factory DoorAlert.fromMap(String id, Map<dynamic, dynamic> map) {
    return DoorAlert(
      id: id,
      timestamp: (map['timestamp'] is int) ? map['timestamp'] as int : 0,
      message: (map['message'] ?? 'Cảnh báo: Cửa bị mở!').toString(),
      imageUrl: (map['image_url'] ?? '').toString(),
    );
  }
}
