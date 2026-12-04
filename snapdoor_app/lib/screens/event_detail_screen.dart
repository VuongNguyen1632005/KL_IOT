import 'package:flutter/material.dart';
import 'package:intl/intl.dart';
import '../models/doorguard_models.dart';
import '../services/api_service.dart';

class EventDetailScreen extends StatelessWidget {
  final DoorGuardApiService api;
  final DoorEvent event;

  const EventDetailScreen({
    super.key,
    required this.api,
    required this.event,
  });

  String _formatTime() {
    if (!event.timeValid || event.timestamp == null) {
      return 'Chưa xác định thời gian (time_valid = false)';
    }
    return DateFormat('HH:mm:ss • dd/MM/yyyy')
        .format(DateTime.fromMillisecondsSinceEpoch(event.timestamp!));
  }

  @override
  Widget build(BuildContext context) {
    final cs = Theme.of(context).colorScheme;
    return Scaffold(
      appBar: AppBar(title: const Text('Chi tiết sự kiện')),
      body: ListView(
        padding: const EdgeInsets.all(16),
        children: [
          ClipRRect(
            borderRadius: BorderRadius.circular(16),
            child: event.imageCommitted
                ? Image.network(
                    api.eventImageUrl(event.eventId),
                    headers: api.authHeaders,
                    height: 240,
                    width: double.infinity,
                    fit: BoxFit.cover,
                    errorBuilder: (_, __, ___) => Container(
                      height: 200,
                      color: cs.surfaceContainerHighest,
                      alignment: Alignment.center,
                      child: const Column(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          Icon(Icons.broken_image_outlined, size: 42),
                          SizedBox(height: 8),
                          Text('Không thể tải ảnh JPEG từ Cloud'),
                        ],
                      ),
                    ),
                  )
                : Container(
                    height: 160,
                    color: cs.surfaceContainerHighest,
                    alignment: Alignment.center,
                    padding: const EdgeInsets.all(16),
                    child: Column(
                      mainAxisSize: MainAxisSize.min,
                      children: [
                        const Icon(Icons.no_photography_outlined, size: 42),
                        const SizedBox(height: 8),
                        Text(
                          'Không có ảnh (${event.imageStatus})',
                          style: const TextStyle(fontWeight: FontWeight.w600),
                        ),
                        const SizedBox(height: 4),
                        const Text(
                          'Hệ thống giữ nguyên bản ghi metadata-only, không tạo ảnh giả.',
                          textAlign: TextAlign.center,
                          style: TextStyle(fontSize: 12),
                        ),
                      ],
                    ),
                  ),
          ),
          const SizedBox(height: 16),
          Card(
            child: Padding(
              padding: const EdgeInsets.all(16),
              child: Column(
                children: [
                  _DetailRow(label: 'Mã sự kiện', value: event.eventId),
                  _DetailRow(label: 'Loại sự kiện', value: event.eventType),
                  _DetailRow(label: 'Thời điểm', value: _formatTime()),
                  _DetailRow(label: 'Chế độ bảo vệ', value: event.armed ? 'Đang bật (Armed)' : 'Đang tắt (Disarmed)'),
                  _DetailRow(label: 'Còi báo động', value: event.buzzerTriggered ? 'Đã kích hoạt (ON)' : 'Không kích hoạt (OFF)'),
                  _DetailRow(label: 'Nguồn lưu trữ', value: event.provider.toUpperCase()),
                  _DetailRow(label: 'Boot ID', value: event.bootId),
                ],
              ),
            ),
          ),
        ],
      ),
    );
  }
}

class _DetailRow extends StatelessWidget {
  final String label;
  final String value;

  const _DetailRow({required this.label, required this.value});

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 8),
      child: Row(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          SizedBox(
            width: 130,
            child: Text(
              label,
              style: TextStyle(
                color: Theme.of(context).colorScheme.onSurfaceVariant,
                fontWeight: FontWeight.w500,
              ),
            ),
          ),
          Expanded(
            child: Text(
              value,
              textAlign: TextAlign.right,
              style: const TextStyle(fontWeight: FontWeight.w600),
            ),
          ),
        ],
      ),
    );
  }
}
