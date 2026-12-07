import 'dart:convert';
import 'package:flutter/material.dart';
import 'package:http/http.dart' as http;
import '../models/doorguard_models.dart';
import '../services/api_service.dart';
import 'live_camera_screen.dart';

class SettingsTab extends StatefulWidget {
  final DoorGuardApiService api;
  final String deviceId;
  final VoidCallback onLoggedOut;

  const SettingsTab({
    super.key,
    required this.api,
    required this.deviceId,
    required this.onLoggedOut,
  });

  @override
  State<SettingsTab> createState() => _SettingsTabState();
}

class _SettingsTabState extends State<SettingsTab> {
  DeviceOverview? _overview;
  bool _loading = true;
  RemoteCommand? _lastCommand;
  bool _sendingCmd = false;
  bool _localOnline = false;
  bool? _localBuzzerEnabled;
  int? _localBuzzerDurationSec;
  bool? _localNotifyEnabled;

  @override
  void initState() {
    super.initState();
    _load();
  }

  Future<void> _load() async {
    setState(() => _loading = _overview == null);
    try {
      final data = await widget.api.getOverview(widget.deviceId);
      bool localOk = false;
      bool? localBuzzer;
      int? localDuration;
      bool? localNotify;
      try {
        final ping = await http
            .get(Uri.http('10.174.105.48:81', '/status'))
            .timeout(const Duration(seconds: 2));
        if (ping.statusCode == 200) {
          localOk = true;
          final body = jsonDecode(ping.body);
          if (body is Map<String, dynamic>) {
            if (body['buzzer_enabled'] is bool) localBuzzer = body['buzzer_enabled'] as bool;
            if (body['buzzer_duration'] is num) localDuration = (body['buzzer_duration'] as num).toInt();
            if (body['notification_enabled'] is bool) localNotify = body['notification_enabled'] as bool;
          }
        }
      } catch (_) {}
      if (mounted) {
        setState(() {
          _overview = data;
          _localOnline = localOk;
          if (localOk) {
            _localBuzzerEnabled = localBuzzer;
            _localBuzzerDurationSec = localDuration;
            _localNotifyEnabled = localNotify;
          }
        });
      }
    } finally {
      if (mounted) setState(() => _loading = false);
    }
  }

  Future<void> _updateConfig({
    bool? buzzerEnabled,
    int? buzzerDurationSec,
    bool? notifyEnabled,
  }) async {
    try {
      await widget.api.updateConfig(
        widget.deviceId,
        buzzerEnabled: buzzerEnabled,
        buzzerDurationSec: buzzerDurationSec,
        notifyEnabled: notifyEnabled,
      );
      String feedback = 'Đã cập nhật cấu hình';
      if (buzzerEnabled != null || buzzerDurationSec != null || notifyEnabled != null) {
        final params = <String, String>{};
        if (buzzerEnabled != null) params['enabled'] = buzzerEnabled ? '1' : '0';
        if (buzzerDurationSec != null) params['duration'] = '$buzzerDurationSec';
        if (notifyEnabled != null) params['notify'] = notifyEnabled ? '1' : '0';
        try {
          final localUri = Uri.http('10.174.105.48:81', '/buzzer', params);
          final res = await http.get(localUri).timeout(const Duration(seconds: 3));
          if (res.statusCode == 200) {
            if (buzzerEnabled != null) {
              feedback = buzzerEnabled ? 'ESP32 đã lưu NVS: BẬT còi hú!' : 'ESP32 đã lưu NVS: TẮT còi hú!';
            } else if (buzzerDurationSec != null) {
              feedback = 'ESP32 đã lưu NVS: Thời gian hú ${buzzerDurationSec}s!';
            } else if (notifyEnabled != null) {
              feedback = notifyEnabled
                  ? 'ESP32 & App đã lưu: BẬT thông báo!'
                  : 'ESP32 & App đã lưu: TẮT thông báo!';
            }
          } else {
            feedback = 'ESP32 phản hồi lỗi HTTP ${res.statusCode}';
          }
        } catch (_) {
          feedback = 'Không kết nối được ESP32 cục bộ (10.174.105.48:81)';
        }
      }
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text(feedback)),
        );
      }
      await _load();
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Lỗi cập nhật cấu hình: $e')),
        );
      }
    }
  }

  Future<void> _runCommand(String type) async {
    setState(() => _sendingCmd = true);
    try {
      String localMsg = '';
      if (type == 'test_buzzer' || type == 'test_capture') {
        try {
          final localUri = Uri.http('10.174.105.48:81', '/$type');
          final res = await http.get(localUri).timeout(const Duration(seconds: 15));
          if (res.statusCode == 200) {
            if (mounted && !_localOnline) setState(() => _localOnline = true);
            if (type == 'test_buzzer') {
              localMsg = 'ESP32 đã thực hiện Test còi thành công!';
            } else if (res.body.contains('"uploaded":true')) {
              localMsg = 'ESP32 đã chụp ảnh & tải lên Cloud thành công!';
            } else {
              localMsg = 'ESP32 đã chụp nhưng chưa tải được lên Cloud';
            }
          } else {
            localMsg = 'ESP32 phản hồi lỗi HTTP ${res.statusCode}';
          }
        } catch (_) {
          localMsg = 'Không kết nối được ESP32 cục bộ (10.174.105.48:81)';
        }
      }
      final cmd = await widget.api.createCommand(widget.deviceId, type);
      if (mounted) setState(() => _lastCommand = cmd);
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(
            content: Text(
              localMsg.isNotEmpty
                  ? localMsg
                  : 'Đã gửi lệnh $type (${cmd.commandId}) — đang chờ ACK từ thiết bị',
            ),
          ),
        );
      }
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Không thể gửi lệnh: $e')),
        );
      }
    } finally {
      if (mounted) setState(() => _sendingCmd = false);
    }
  }

  Future<void> _refreshCommand() async {
    final cmd = _lastCommand;
    if (cmd == null) return;
    try {
      final updated = await widget.api.getCommand(widget.deviceId, cmd.commandId);
      if (mounted) setState(() => _lastCommand = updated);
    } catch (_) {}
  }

  Future<void> _pickDuration(int current) async {
    final options = [10, 20, 30, 45, 60];
    final chosen = await showModalBottomSheet<int>(
      context: context,
      builder: (ctx) => SafeArea(
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            const ListTile(
              title: Text('Chọn thời gian hú còi (1–60 giây)', style: TextStyle(fontWeight: FontWeight.bold)),
            ),
            ...options.map(
              (sec) => ListTile(
                title: Text('$sec giây'),
                trailing: sec == current ? const Icon(Icons.check, color: Colors.blue) : null,
                onTap: () => Navigator.pop(ctx, sec),
              ),
            ),
          ],
        ),
      ),
    );
    if (chosen != null && chosen != current) {
      await _updateConfig(buzzerDurationSec: chosen);
    }
  }

  Future<void> _logout() async {
    await widget.api.logout();
    if (mounted) widget.onLoggedOut();
  }

  @override
  Widget build(BuildContext context) {
    if (_loading || _overview == null) {
      return const Center(child: CircularProgressIndicator());
    }
    final ov = _overview!;
    final cfg = ov.desiredConfig;
    final buzzerEnabled = _localBuzzerEnabled ?? cfg.buzzerEnabled;
    final buzzerDurationSec = _localBuzzerDurationSec ?? cfg.buzzerDurationSec;
    final notifyEnabled = _localNotifyEnabled ?? cfg.notifyEnabled;

    return RefreshIndicator(
      onRefresh: _load,
      child: ListView(
        padding: const EdgeInsets.all(16),
        children: [
          const _SectionHeader('BÁO ĐỘNG'),
          Card(
            child: Column(
              children: [
                SwitchListTile(
                  title: const Text('Còi hú mặc định'),
                  value: buzzerEnabled,
                  onChanged: (v) => _updateConfig(buzzerEnabled: v),
                ),
                const Divider(height: 1),
                ListTile(
                  title: const Text('Thời gian hú'),
                  trailing: Text('${buzzerDurationSec}s ›', style: const TextStyle(fontWeight: FontWeight.w600)),
                  onTap: () => _pickDuration(buzzerDurationSec),
                ),
              ],
            ),
          ),
          const SizedBox(height: 16),

          const _SectionHeader('THÔNG BÁO'),
          Card(
            child: SwitchListTile(
              title: const Text('Push notification (FCM)'),
              value: notifyEnabled,
              onChanged: (v) => _updateConfig(notifyEnabled: v),
            ),
          ),
          const SizedBox(height: 16),

          const _SectionHeader('THIẾT BỊ & KIỂM TRA TỪ XA'),
          Card(
            child: Column(
              children: [
                ListTile(
                  title: const Text('Kết nối'),
                  trailing: Text(
                    (_localOnline || ov.deviceOnline) ? '● Online' : '● Offline',
                    style: TextStyle(
                      fontWeight: FontWeight.bold,
                      color: (_localOnline || ov.deviceOnline) ? Colors.green : Colors.red,
                    ),
                  ),
                ),
                const Divider(height: 1),
                ListTile(
                  title: const Text('Test còi'),
                  subtitle: const Text('Tạo command_id & chờ ACK (GPIO12 chưa xác minh sẽ báo bị khóa)'),
                  trailing: const Icon(Icons.chevron_right),
                  enabled: !_sendingCmd,
                  onTap: () => _runCommand('test_buzzer'),
                ),
                const Divider(height: 1),
                ListTile(
                  title: const Text('Test chụp ảnh'),
                  subtitle: const Text('Phân biệt chụp thành công & lưu Cloud thành công'),
                  trailing: const Icon(Icons.chevron_right),
                  enabled: !_sendingCmd,
                  onTap: () => _runCommand('test_capture'),
                ),
                const Divider(height: 1),
                ListTile(
                  title: const Text('Camera trực tiếp (MJPEG)'),
                  subtitle: const Text('Xem luồng video trực tiếp từ ESP32-CAM'),
                  trailing: const Icon(Icons.videocam_outlined),
                  onTap: () => Navigator.of(context).push(
                    MaterialPageRoute(
                      builder: (_) => LiveCameraScreen(
                        initialStreamUrl: ov.heartbeat.streamUrl.isNotEmpty
                            ? ov.heartbeat.streamUrl
                            : 'https://firebase-ingress.onrender.com/stream/${widget.deviceId}',
                      ),
                    ),
                  ),
                ),
              ],
            ),
          ),

          if (_lastCommand != null) ...[
            const SizedBox(height: 12),
            Card(
              color: Colors.blue.shade50,
              child: ListTile(
                title: Text('Lệnh gần nhất: ${_lastCommand!.type}'),
                subtitle: Text(
                  'Trạng thái: ${_lastCommand!.status.toUpperCase()}'
                  '${_lastCommand!.message != null ? ' — ${_lastCommand!.message}' : ''}',
                ),
                trailing: IconButton(
                  icon: const Icon(Icons.refresh),
                  onPressed: _refreshCommand,
                ),
              ),
            ),
          ],

          const SizedBox(height: 20),
          OutlinedButton.icon(
            onPressed: _logout,
            icon: const Icon(Icons.logout, color: Colors.red),
            label: const Text('Đăng xuất', style: TextStyle(color: Colors.red)),
          ),
        ],
      ),
    );
  }
}

class _SectionHeader extends StatelessWidget {
  final String text;
  const _SectionHeader(this.text);

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: const EdgeInsets.only(left: 4, bottom: 6),
      child: Text(
        text,
        style: Theme.of(context).textTheme.labelMedium?.copyWith(
              fontWeight: FontWeight.bold,
              color: Theme.of(context).colorScheme.onSurfaceVariant,
            ),
      ),
    );
  }
}
