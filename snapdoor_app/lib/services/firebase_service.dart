import 'package:firebase_database/firebase_database.dart';
import '../models/device_state.dart';

class FirebaseService {
  final DatabaseReference _db = FirebaseDatabase.instance.ref();

  /// Lắng nghe trạng thái thiết bị từ ESP32-CAM (/device/status)
  Stream<DeviceStatus> watchDeviceStatus() {
    return _db.child('device/status').onValue.map((event) {
      final value = event.snapshot.value;
      if (value is Map) {
        return DeviceStatus.fromMap(value);
      }
      return DeviceStatus.fromMap(null);
    });
  }

  /// Lắng nghe trạng thái điều khiển (/device/control)
  Stream<DeviceControl> watchDeviceControl() {
    return _db.child('device/control').onValue.map((event) {
      final value = event.snapshot.value;
      if (value is Map) {
        return DeviceControl.fromMap(value);
      }
      return DeviceControl.fromMap(null);
    });
  }

  /// Lắng nghe danh sách cảnh báo (/alerts), sắp xếp mới nhất lên đầu
  Stream<List<DoorAlert>> watchAlerts() {
    return _db.child('alerts').orderByChild('timestamp').onValue.map((event) {
      final value = event.snapshot.value;
      if (value is! Map) return <DoorAlert>[];

      final alerts = <DoorAlert>[];
      value.forEach((key, item) {
        if (item is Map) {
          alerts.add(DoorAlert.fromMap(key.toString(), item));
        }
      });
      alerts.sort((a, b) => b.timestamp.compareTo(a.timestamp));
      return alerts;
    });
  }

  /// Bật / Tắt chế độ bảo vệ (Arm / Disarm)
  Future<void> setArmed(bool armed) async {
    await _db.child('device/control/armed').set(armed);
  }

  /// Bật / Tắt còi cảnh báo (Buzzer)
  Future<void> setBuzzer(bool active) async {
    await _db.child('device/control/buzzer_cmd').set(active);
  }

  /// Xóa một bản ghi cảnh báo
  Future<void> deleteAlert(String alertId) async {
    await _db.child('alerts/$alertId').remove();
  }
}
