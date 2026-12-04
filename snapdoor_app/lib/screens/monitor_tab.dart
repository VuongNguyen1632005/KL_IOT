import 'package:flutter/material.dart';
import 'package:intl/intl.dart';
import '../models/doorguard_models.dart';
import '../services/api_service.dart';
import 'event_detail_screen.dart';

class MonitorTab extends StatefulWidget {
  final DoorGuardApiService api;
  final String deviceId;

  const MonitorTab({
    super.key,
    required this.api,
    required this.deviceId,
  });

  @override
  State<MonitorTab> createState() => _MonitorTabState();
}

class _MonitorTabState extends State<MonitorTab> {
  DeviceOverview? _overview;
  bool _loading = true;
  bool _updatingArm = false;
  String? _error;

  @override
  void initState() {
    super.initState();
    _load();
  }

  Future<void> _load() async {
    setState(() {
      _loading = _overview == null;
      _error = null;
    });
    try {
      final data = await widget.api.getOverview(widget.deviceId);
      if (mounted) setState(() => _overview = data);
    } catch (e) {
      if (mounted) setState(() => _error = 'Không thể tải trạng thái: $e');
    } finally {
      if (mounted) setState(() => _loading = false);
    }
  }

  Future<void> _toggleArmed() async {
    final ov = _overview;
    if (ov == null) return;
    setState(() => _updatingArm = true);
    try {
      final targetArmed = !ov.desiredConfig.armed;
      await widget.api.updateConfig(widget.deviceId, armed: targetArmed);
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(
            content: Text(
              targetArmed
                  ? 'Đã gửi lệnh BẬT bảo vệ — đang chờ ESP32-CAM xác nhận'
                  : 'Đã gửi lệnh TẮT bảo vệ — đang chờ ESP32-CAM xác nhận',
            ),
          ),
        );
      }
      await _load();
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Lỗi gửi cấu hình: $e')),
        );
      }
    } finally {
      if (mounted) setState(() => _updatingArm = false);
    }
  }

  String _formatTime(int? ms) {
    if (ms == null || ms <= 0) return 'Chưa xác định thời gian';
    return DateFormat('HH:mm:ss • dd/MM/yyyy').format(DateTime.fromMillisecondsSinceEpoch(ms));
  }

  @override
  Widget build(BuildContext context) {
    if (_loading) {
      return const Center(child: CircularProgressIndicator());
    }
    if (_error != null && _overview == null) {
      return Center(
        child: Padding(
          padding: const EdgeInsets.all(24),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              const Icon(Icons.cloud_off, size: 48, color: Colors.red),
              const SizedBox(height: 12),
              Text(_error!, textAlign: TextAlign.center),
              const SizedBox(height: 16),
              FilledButton(onPressed: _load, child: const Text('Thử lại')),
            ],
          ),
        ),
      );
    }

    final ov = _overview!;
    final armedActual = ov.heartbeat.armedApplied;
    final pendingSync = ov.pendingConfigSync;
    final cs = Theme.of(context).colorScheme;

    return RefreshIndicator(
      onRefresh: _load,
      child: ListView(
        padding: const EdgeInsets.all(16),
        children: [
          // Separated App / Cloud / Device status strip
          Wrap(
            spacing: 8,
            runSpacing: 8,
            children: [
              _StatusChip(
                label: ov.deviceOnline ? 'ESP32: Online' : 'ESP32: Offline',
                color: ov.deviceOnline ? Colors.green : Colors.red,
                icon: ov.deviceOnline ? Icons.wifi : Icons.wifi_off,
              ),
              _StatusChip(
                label: ov.cloudHealth.firebaseHealthy ? 'Firebase: OK' : 'Firebase: Lỗi',
                color: ov.cloudHealth.firebaseHealthy ? Colors.blue : Colors.orange,
                icon: Icons.cloud_done_outlined,
              ),
              _StatusChip(
                label: ov.cloudHealth.supabaseHealthy ? 'Supabase: Backup OK' : 'Supabase: Lỗi',
                color: ov.cloudHealth.supabaseHealthy ? Colors.teal : Colors.red,
                icon: Icons.backup_outlined,
              ),
            ],
          ),
          const SizedBox(height: 16),

          // Main System Armed Card (matching Slide 19 mockup)
          Card(
            elevation: 0,
            color: armedActual ? Colors.red.shade50 : Colors.green.shade50,
            shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(20)),
            child: Padding(
              padding: const EdgeInsets.all(20),
              child: Column(
                children: [
                  Icon(
                    armedActual ? Icons.gpp_good : Icons.gpp_maybe_outlined,
                    size: 56,
                    color: armedActual ? Colors.red.shade700 : Colors.green.shade700,
                  ),
                  const SizedBox(height: 8),
                  Text(
                    armedActual ? 'HỆ THỐNG ĐANG BẬT' : 'HỆ THỐNG ĐANG TẮT',
                    style: Theme.of(context).textTheme.titleLarge?.copyWith(
                          fontWeight: FontWeight.bold,
                          color: armedActual ? Colors.red.shade800 : Colors.green.shade800,
                        ),
                  ),
                  const SizedBox(height: 4),
                  Text(
                    armedActual
                        ? 'Cửa mở → chụp ảnh + còi hú (${ov.desiredConfig.buzzerDurationSec}s)'
                        : 'Chế độ tạm tắt báo động',
                    style: Theme.of(context).textTheme.bodyMedium?.copyWith(
                          color: Colors.black87,
                        ),
                  ),
                  if (pendingSync) ...[
                    const SizedBox(height: 10),
                    Container(
                      padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 6),
                      decoration: BoxDecoration(
                        color: Colors.amber.shade100,
                        borderRadius: BorderRadius.circular(12),
                      ),
                      child: Text(
                        'Đang chờ thiết bị xác nhận cấu hình v${ov.desiredConfig.configVersion} (hiện tại v${ov.heartbeat.appliedConfigVersion})',
                        textAlign: TextAlign.center,
                        style: TextStyle(
                          fontSize: 12,
                          color: Colors.amber.shade900,
                          fontWeight: FontWeight.w600,
                        ),
                      ),
                    ),
                  ],
                  const SizedBox(height: 16),
                  SizedBox(
                    width: double.infinity,
                    child: FilledButton(
                      onPressed: _updatingArm ? null : _toggleArmed,
                      style: FilledButton.styleFrom(
                        backgroundColor: armedActual ? Colors.red.shade700 : Colors.blue.shade700,
                        padding: const EdgeInsets.symmetric(vertical: 14),
                        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(14)),
                      ),
                      child: Text(
                        _updatingArm
                            ? 'Đang gửi lệnh...'
                            : (ov.desiredConfig.armed ? 'TẮT BÁO ĐỘNG' : 'BẬT BÁO ĐỘNG'),
                        style: const TextStyle(fontWeight: FontWeight.bold, fontSize: 15),
                      ),
                    ),
                  ),
                ],
              ),
            ),
          ),
          const SizedBox(height: 16),

          // Door & Buzzer 2-column cards
          Row(
            children: [
              Expanded(
                child: Card(
                  child: Padding(
                    padding: const EdgeInsets.all(16),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        const Row(
                          children: [
                            Icon(Icons.door_front_door_outlined, size: 18),
                            SizedBox(width: 6),
                            Text('CỬA', style: TextStyle(fontWeight: FontWeight.w600)),
                          ],
                        ),
                        const SizedBox(height: 10),
                        Text(
                          ov.heartbeat.doorOpen ? '● ĐANG MỞ' : '● ĐANG ĐÓNG',
                          style: TextStyle(
                            fontWeight: FontWeight.bold,
                            color: ov.heartbeat.doorOpen ? Colors.red : Colors.green,
                          ),
                        ),
                        const SizedBox(height: 6),
                        Text(
                          'Liên lạc cuối:\n${_formatTime(ov.heartbeat.lastSeen)}',
                          style: Theme.of(context).textTheme.bodySmall,
                        ),
                      ],
                    ),
                  ),
                ),
              ),
              const SizedBox(width: 12),
              Expanded(
                child: Card(
                  child: Padding(
                    padding: const EdgeInsets.all(16),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        const Row(
                          children: [
                            Icon(Icons.notifications_active_outlined, size: 18),
                            SizedBox(width: 6),
                            Text('CÒI HÚ', style: TextStyle(fontWeight: FontWeight.w600)),
                          ],
                        ),
                        const SizedBox(height: 10),
                        Text(
                          ov.heartbeat.buzzerActive
                              ? '● ĐANG HÚ'
                              : (ov.desiredConfig.buzzerEnabled ? '● Sẵn sàng' : '● Đang tắt'),
                          style: TextStyle(
                            fontWeight: FontWeight.bold,
                            color: ov.heartbeat.buzzerActive
                                ? Colors.red
                                : (ov.desiredConfig.buzzerEnabled ? Colors.orange : Colors.grey),
                          ),
                        ),
                        const SizedBox(height: 6),
                        Text(
                          'Chỉ khi Armed\nThời lượng: ${ov.desiredConfig.buzzerDurationSec}s',
                          style: Theme.of(context).textTheme.bodySmall,
                        ),
                      ],
                    ),
                  ),
                ),
              ),
            ],
          ),
          const SizedBox(height: 16),

          // Latest Event Photo Card
          if (ov.latestEvent != null)
            Card(
              clipBehavior: Clip.antiAlias,
              child: InkWell(
                onTap: () => Navigator.of(context).push(
                  MaterialPageRoute(
                    builder: (_) => EventDetailScreen(
                      api: widget.api,
                      event: ov.latestEvent!,
                    ),
                  ),
                ),
                child: Padding(
                  padding: const EdgeInsets.all(16),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Row(
                        mainAxisAlignment: MainAxisAlignment.spaceBetween,
                        children: [
                          const Text(
                            'ẢNH MỚI NHẤT',
                            style: TextStyle(fontWeight: FontWeight.bold),
                          ),
                          Text(
                            'Xem chi tiết ›',
                            style: TextStyle(color: cs.primary, fontWeight: FontWeight.w600),
                          ),
                        ],
                      ),
                      const SizedBox(height: 12),
                      if (ov.latestEvent!.imageCommitted)
                        ClipRRect(
                          borderRadius: BorderRadius.circular(12),
                          child: Image.network(
                            widget.api.eventImageUrl(ov.latestEvent!.eventId),
                            headers: widget.api.authHeaders,
                            height: 180,
                            width: double.infinity,
                            fit: BoxFit.cover,
                            errorBuilder: (_, __, ___) => Container(
                              height: 140,
                              color: cs.surfaceContainerHighest,
                              alignment: Alignment.center,
                              child: const Text('Không thể tải ảnh từ Cloud'),
                            ),
                          ),
                        )
                      else
                        Container(
                          height: 100,
                          width: double.infinity,
                          decoration: BoxDecoration(
                            color: cs.surfaceContainerHighest,
                            borderRadius: BorderRadius.circular(12),
                          ),
                          alignment: Alignment.center,
                          child: const Text('Sự kiện chỉ có metadata (không có ảnh)'),
                        ),
                      const SizedBox(height: 8),
                      Text(
                        ov.latestEvent!.timeValid
                            ? _formatTime(ov.latestEvent!.timestamp)
                            : 'Chưa xác định thời gian (time_valid=false)',
                        style: Theme.of(context).textTheme.bodySmall,
                      ),
                    ],
                  ),
                ),
              ),
            ),
        ],
      ),
    );
  }
}

class _StatusChip extends StatelessWidget {
  final String label;
  final Color color;
  final IconData icon;

  const _StatusChip({
    required this.label,
    required this.color,
    required this.icon,
  });

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
      decoration: BoxDecoration(
        color: color.withValues(alpha: 0.12),
        borderRadius: BorderRadius.circular(20),
        border: Border.all(color: color.withValues(alpha: 0.4)),
      ),
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          Icon(icon, size: 14, color: color),
          const SizedBox(width: 5),
          Text(
            label,
            style: TextStyle(fontSize: 12, fontWeight: FontWeight.w600, color: color),
          ),
        ],
      ),
    );
  }
}
