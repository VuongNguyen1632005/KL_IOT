import 'dart:async';
import 'dart:convert';
import 'package:flutter/material.dart';
import 'package:http/http.dart' as http;
import 'package:intl/intl.dart';
import '../models/doorguard_models.dart';
import '../services/api_service.dart';
import 'event_detail_screen.dart';
import 'live_camera_screen.dart';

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
  bool? _localDoorOpen;
  bool _localOnline = false;
  int _localFailCount = 0;
  DateTime? _localLastSeen;
  Timer? _doorPollTimer;
  Timer? _overviewPollTimer;

  @override
  void initState() {
    super.initState();
    _load();
    _pollLocalDoor();
    _doorPollTimer = Timer.periodic(const Duration(seconds: 3), (_) => _pollLocalDoor());
    _overviewPollTimer = Timer.periodic(const Duration(seconds: 4), (_) => _silentRefreshOverview());
  }

  @override
  void dispose() {
    _doorPollTimer?.cancel();
    _overviewPollTimer?.cancel();
    super.dispose();
  }

  Future<void> _silentRefreshOverview() async {
    if (!mounted) return;
    try {
      final data = await widget.api.getOverview(widget.deviceId);
      if (mounted) setState(() => _overview = data);
    } catch (_) {}
  }

  Future<void> _pollLocalDoor() async {
    try {
      final res = await http
          .get(Uri.http('10.174.105.48:81', '/status'))
          .timeout(const Duration(seconds: 3));
      if (res.statusCode == 200 && mounted) {
        _localFailCount = 0;
        final data = jsonDecode(res.body);
        if (data is Map && data['door_open'] is bool) {
          final isOpen = data['door_open'] as bool;
          setState(() {
            _localDoorOpen = isOpen;
            _localOnline = true;
            _localLastSeen = DateTime.now();
          });
        }
      }
    } catch (_) {
      _localFailCount++;
      if (_localFailCount >= 3 && mounted && _localOnline) {
        setState(() => _localOnline = false);
      }
    }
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
    setState(() => _updatingArm = true);
    try {
      final res = await http
          .get(Uri.http('10.174.105.48:81', '/stop_buzzer'))
          .timeout(const Duration(seconds: 3));
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(
            behavior: SnackBarBehavior.floating,
            content: Text(
              res.statusCode == 200
                  ? 'Đã tắt còi báo động!'
                  : 'ESP32 phản hồi lỗi HTTP ${res.statusCode}',
            ),
          ),
        );
      }
    } catch (_) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          const SnackBar(
            behavior: SnackBarBehavior.floating,
            content: Text('Không kết nối được ESP32 cục bộ (10.174.105.48:81)'),
          ),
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
              const Icon(Icons.cloud_off_rounded, size: 52, color: Color(0xFFDC2626)),
              const SizedBox(height: 12),
              Text(_error!, textAlign: TextAlign.center),
              const SizedBox(height: 16),
              FilledButton.icon(
                onPressed: _load,
                icon: const Icon(Icons.refresh),
                label: const Text('Thử lại'),
              ),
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
        padding: const EdgeInsets.fromLTRB(16, 8, 16, 24),
        children: [
          // Separated App / Cloud / Device status pills
          SingleChildScrollView(
            scrollDirection: Axis.horizontal,
            child: Row(
              children: [
                _StatusPill(
                  label: (_localOnline || ov.deviceOnline) ? 'ESP32 Online' : 'ESP32 Offline',
                  color: (_localOnline || ov.deviceOnline) ? const Color(0xFF16A34A) : const Color(0xFFDC2626),
                  icon: (_localOnline || ov.deviceOnline) ? Icons.wifi_rounded : Icons.wifi_off_rounded,
                ),
                const SizedBox(width: 8),
                _StatusPill(
                  label: ov.cloudHealth.firebaseHealthy ? 'Firebase OK' : 'Firebase Lỗi',
                  color: ov.cloudHealth.firebaseHealthy ? const Color(0xFF2563EB) : const Color(0xFFD97706),
                  icon: Icons.cloud_done_rounded,
                ),
                const SizedBox(width: 8),
                _StatusPill(
                  label: ov.cloudHealth.supabaseHealthy ? 'Supabase Backup' : 'Supabase Lỗi',
                  color: ov.cloudHealth.supabaseHealthy ? const Color(0xFF0D9488) : const Color(0xFFDC2626),
                  icon: Icons.backup_rounded,
                ),
              ],
            ),
          ),
          const SizedBox(height: 16),

          // Hero Armed Card (matching Slide 19 mockup)
          Container(
            decoration: BoxDecoration(
              gradient: LinearGradient(
                begin: Alignment.topCenter,
                end: Alignment.bottomCenter,
                colors: armedActual
                    ? [const Color(0xFFFFF1F2), const Color(0xFFFFE4E6)]
                    : [const Color(0xFFECFDF5), const Color(0xFFD1FAE5)],
              ),
              borderRadius: BorderRadius.circular(24),
              border: Border.all(
                color: armedActual ? const Color(0xFFFECDD3) : const Color(0xFFA7F3D0),
              ),
            ),
            padding: const EdgeInsets.all(22),
            child: Column(
              children: [
                Container(
                  width: 72,
                  height: 72,
                  decoration: BoxDecoration(
                    shape: BoxShape.circle,
                    color: armedActual
                        ? const Color(0xFFDC2626).withValues(alpha: 0.14)
                        : const Color(0xFF16A34A).withValues(alpha: 0.14),
                  ),
                  child: Icon(
                    armedActual ? Icons.verified_user_rounded : Icons.shield_outlined,
                    size: 40,
                    color: armedActual ? const Color(0xFFDC2626) : const Color(0xFF16A34A),
                  ),
                ),
                const SizedBox(height: 14),
                Text(
                  armedActual ? 'HỆ THỐNG ĐANG BẬT' : 'HỆ THỐNG ĐANG TẮT',
                  style: TextStyle(
                    fontSize: 20,
                    fontWeight: FontWeight.w800,
                    letterSpacing: 0.2,
                    color: armedActual ? const Color(0xFF991B1B) : const Color(0xFF166534),
                  ),
                ),
                const SizedBox(height: 4),
                Text(
                  armedActual
                      ? 'Cửa mở → chụp ảnh + còi hú (${ov.desiredConfig.buzzerDurationSec}s)'
                      : 'Chế độ tạm tắt báo động',
                  style: const TextStyle(fontSize: 13, color: Color(0xFF475569)),
                ),
                const SizedBox(height: 18),
                SizedBox(
                  width: double.infinity,
                  child: FilledButton(
                    onPressed: _updatingArm ? null : _toggleArmed,
                    style: FilledButton.styleFrom(
                      backgroundColor: const Color(0xFFDC2626),
                      foregroundColor: Colors.white,
                      padding: const EdgeInsets.symmetric(vertical: 15),
                      shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(16)),
                      elevation: 0,
                    ),
                    child: Row(
                      mainAxisAlignment: MainAxisAlignment.center,
                      children: [
                        Text(
                          _updatingArm ? 'ĐANG TẮT CÒI...' : 'TẮT CÒI BÁO ĐỘNG',
                          style: const TextStyle(fontWeight: FontWeight.w800, fontSize: 15, letterSpacing: 0.4),
                        ),
                        const SizedBox(width: 6),
                        const Icon(Icons.chevron_right_rounded, size: 20),
                      ],
                    ),
                  ),
                ),
              ],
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
                            Icon(Icons.door_front_door_outlined, size: 18, color: Color(0xFF64748B)),
                            SizedBox(width: 6),
                            Text(
                              'CỬA',
                              style: TextStyle(
                                fontSize: 12,
                                fontWeight: FontWeight.w700,
                                color: Color(0xFF64748B),
                                letterSpacing: 0.5,
                              ),
                            ),
                          ],
                        ),
                        const SizedBox(height: 12),
                        Row(
                          children: [
                            Container(
                              width: 8,
                              height: 8,
                              decoration: BoxDecoration(
                                shape: BoxShape.circle,
                                color: (_localDoorOpen ?? ov.heartbeat.doorOpen) ? const Color(0xFFDC2626) : const Color(0xFF16A34A),
                              ),
                            ),
                            const SizedBox(width: 6),
                            Text(
                              (_localDoorOpen ?? ov.heartbeat.doorOpen) ? 'ĐANG MỞ' : 'ĐANG ĐÓNG',
                              style: TextStyle(
                                fontSize: 15,
                                fontWeight: FontWeight.w800,
                                color: (_localDoorOpen ?? ov.heartbeat.doorOpen) ? const Color(0xFFDC2626) : const Color(0xFF16A34A),
                              ),
                            ),
                          ],
                        ),
                        const SizedBox(height: 8),
                        Text(
                          DateFormat('HH:mm:ss').format(
                            _localLastSeen ??
                                DateTime.fromMillisecondsSinceEpoch(
                                  ov.heartbeat.lastSeen > 0
                                      ? ov.heartbeat.lastSeen
                                      : DateTime.now().millisecondsSinceEpoch,
                                ),
                          ),
                          style: const TextStyle(fontSize: 12, color: Color(0xFF94A3B8)),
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
                            Icon(Icons.notifications_active_outlined, size: 18, color: Color(0xFF64748B)),
                            SizedBox(width: 6),
                            Text(
                              'CÒI HÚ',
                              style: TextStyle(
                                fontSize: 12,
                                fontWeight: FontWeight.w700,
                                color: Color(0xFF64748B),
                                letterSpacing: 0.5,
                              ),
                            ),
                          ],
                        ),
                        const SizedBox(height: 12),
                        Text(
                          ov.heartbeat.buzzerActive
                              ? 'ĐANG HÚ'
                              : (ov.desiredConfig.buzzerEnabled ? 'SẴN SÀNG' : 'ĐANG TẮT'),
                          style: TextStyle(
                            fontSize: 15,
                            fontWeight: FontWeight.w800,
                            color: ov.heartbeat.buzzerActive
                                ? const Color(0xFFDC2626)
                                : (ov.desiredConfig.buzzerEnabled ? const Color(0xFFEA580C) : const Color(0xFF64748B)),
                          ),
                        ),
                        const SizedBox(height: 8),
                        Text(
                          'chỉ khi Armed • ${ov.desiredConfig.buzzerDurationSec}s',
                          style: const TextStyle(fontSize: 12, color: Color(0xFF94A3B8)),
                        ),
                      ],
                    ),
                  ),
                ),
              ),
            ],
          ),
          const SizedBox(height: 16),

          // Latest Snapshot Card
          if (ov.latestEvent != null)
            Card(
              clipBehavior: Clip.antiAlias,
              child: InkWell(
                onTap: () => Navigator.of(context).push(
                  MaterialPageRoute(
                    builder: (_) => EventDetailScreen(api: widget.api, event: ov.latestEvent!),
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
                            style: TextStyle(
                              fontSize: 12,
                              fontWeight: FontWeight.w700,
                              color: Color(0xFF64748B),
                              letterSpacing: 0.5,
                            ),
                          ),
                          Text(
                            'Xem ›',
                            style: TextStyle(
                              color: cs.primary,
                              fontWeight: FontWeight.w700,
                              fontSize: 13,
                            ),
                          ),
                        ],
                      ),
                      const SizedBox(height: 12),
                      Stack(
                        children: [
                          if (ov.latestEvent!.imageCommitted)
                            ClipRRect(
                              borderRadius: BorderRadius.circular(14),
                              child: Image.network(
                                widget.api.eventImageUrl(ov.latestEvent!.eventId),
                                headers: widget.api.authHeaders,
                                height: 176,
                                width: double.infinity,
                                fit: BoxFit.cover,
                                errorBuilder: (_, _, _) => Container(
                                  height: 140,
                                  color: cs.surfaceContainerHighest,
                                  alignment: Alignment.center,
                                  child: const Text('Không thể tải ảnh từ Cloud'),
                                ),
                              ),
                            )
                          else
                            Container(
                              height: 120,
                              width: double.infinity,
                              decoration: BoxDecoration(
                                color: const Color(0xFFF1F5F9),
                                borderRadius: BorderRadius.circular(14),
                              ),
                              alignment: Alignment.center,
                              child: const Text(
                                'Sự kiện metadata-only (không có ảnh)',
                                style: TextStyle(color: Color(0xFF64748B)),
                              ),
                            ),
                          Positioned(
                            left: 10,
                            bottom: 10,
                            child: Container(
                              padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 4),
                              decoration: BoxDecoration(
                                color: Colors.black.withValues(alpha: 0.55),
                                borderRadius: BorderRadius.circular(8),
                              ),
                              child: Row(
                                mainAxisSize: MainAxisSize.min,
                                children: [
                                  const Icon(Icons.camera_alt_outlined, size: 14, color: Colors.white),
                                  const SizedBox(width: 4),
                                  Text(
                                    ov.latestEvent!.provider.toUpperCase(),
                                    style: const TextStyle(
                                      color: Colors.white,
                                      fontSize: 11,
                                      fontWeight: FontWeight.w600,
                                    ),
                                  ),
                                ],
                              ),
                            ),
                          ),
                        ],
                      ),
                      const SizedBox(height: 10),
                      Row(
                        children: [
                          const Icon(Icons.schedule_rounded, size: 14, color: Color(0xFF94A3B8)),
                          const SizedBox(width: 6),
                          Text(
                            ov.latestEvent!.timeValid
                                ? _formatTime(ov.latestEvent!.timestamp)
                                : 'Chưa xác định thời gian (time_valid=false)',
                            style: const TextStyle(fontSize: 12, color: Color(0xFF64748B)),
                          ),
                        ],
                      ),
                    ],
                  ),
                ),
              ),
            ),
          const SizedBox(height: 16),

          // Live Camera quick action button (keeps 3-tab Word layout intact)
          SizedBox(
            width: double.infinity,
            child: OutlinedButton.icon(
              onPressed: () => Navigator.of(context).push(
                MaterialPageRoute(
                  builder: (_) => LiveCameraScreen(
                    initialStreamUrl: ov.heartbeat.streamUrl.isNotEmpty
                        ? ov.heartbeat.streamUrl
                        : 'https://firebase-ingress.onrender.com/stream/${widget.deviceId}',
                  ),
                ),
              ),
              icon: const Icon(Icons.videocam_rounded),
              label: const Text(
                'Xem Camera trực tiếp (ESP32-CAM)',
                style: TextStyle(fontWeight: FontWeight.w700),
              ),
              style: OutlinedButton.styleFrom(
                padding: const EdgeInsets.symmetric(vertical: 14),
                backgroundColor: Colors.white,
                shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(16)),
              ),
            ),
          ),
        ],
      ),
    );
  }
}

class _StatusPill extends StatelessWidget {
  final String label;
  final Color color;
  final IconData icon;

  const _StatusPill({
    required this.label,
    required this.color,
    required this.icon,
  });

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
      decoration: BoxDecoration(
        color: Colors.white,
        borderRadius: BorderRadius.circular(20),
        border: Border.all(color: color.withValues(alpha: 0.35)),
      ),
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          Icon(icon, size: 14, color: color),
          const SizedBox(width: 5),
          Text(
            label,
            style: TextStyle(fontSize: 12, fontWeight: FontWeight.w700, color: color),
          ),
        ],
      ),
    );
  }
}
