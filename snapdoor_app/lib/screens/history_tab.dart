import 'package:flutter/material.dart';
import 'package:intl/intl.dart';
import '../models/doorguard_models.dart';
import '../services/api_service.dart';
import 'event_detail_screen.dart';

class HistoryTab extends StatefulWidget {
  final DoorGuardApiService api;
  final String deviceId;

  const HistoryTab({
    super.key,
    required this.api,
    required this.deviceId,
  });

  @override
  State<HistoryTab> createState() => _HistoryTabState();
}

class _HistoryTabState extends State<HistoryTab> {
  String _range = 'all'; // today | 7d | all
  int _page = 1;
  bool _loading = true;
  bool _hasMore = false;
  String? _error;
  List<DoorEvent> _items = [];
  Map<String, String> _sourcesStatus = {};

  @override
  void initState() {
    super.initState();
    _load(reset: true);
  }

  Future<void> _load({bool reset = false}) async {
    if (reset) {
      _page = 1;
    }
    setState(() {
      _loading = true;
      _error = null;
    });
    try {
      final res = await widget.api.getEvents(
        widget.deviceId,
        range: _range,
        page: _page,
      );
      if (mounted) {
        setState(() {
          _items = reset ? res.items : [..._items, ...res.items];
          _hasMore = res.hasMore;
          _sourcesStatus = res.sourcesStatus;
        });
      }
    } catch (e) {
      if (mounted) setState(() => _error = 'Lỗi tải lịch sử: $e');
    } finally {
      if (mounted) setState(() => _loading = false);
    }
  }

  String _formatEventTime(DoorEvent ev) {
    if (!ev.timeValid || ev.timestamp == null) {
      return 'Chưa xác định thời gian';
    }
    return DateFormat('HH:mm:ss • dd/MM/yyyy')
        .format(DateTime.fromMillisecondsSinceEpoch(ev.timestamp!));
  }

  @override
  Widget build(BuildContext context) {
    final fbDown = _sourcesStatus['firebase'] != null && _sourcesStatus['firebase'] != 'ok';
    final sbDown = _sourcesStatus['supabase'] != null && _sourcesStatus['supabase'] != 'ok';

    return Column(
      children: [
        // Filter chips (Hôm nay / 7 ngày / Tất cả)
        Padding(
          padding: const EdgeInsets.fromLTRB(16, 12, 16, 8),
          child: Row(
            children: [
              _FilterChip(
                label: 'Hôm nay',
                selected: _range == 'today',
                onTap: () {
                  setState(() => _range = 'today');
                  _load(reset: true);
                },
              ),
              const SizedBox(width: 8),
              _FilterChip(
                label: '7 ngày',
                selected: _range == '7d',
                onTap: () {
                  setState(() => _range = '7d');
                  _load(reset: true);
                },
              ),
              const SizedBox(width: 8),
              _FilterChip(
                label: 'Tất cả',
                selected: _range == 'all',
                onTap: () {
                  setState(() => _range = 'all');
                  _load(reset: true);
                },
              ),
            ],
          ),
        ),

        if (fbDown || sbDown)
          Container(
            width: double.infinity,
            margin: const EdgeInsets.symmetric(horizontal: 16, vertical: 4),
            padding: const EdgeInsets.all(10),
            decoration: BoxDecoration(
              color: Colors.orange.shade50,
              borderRadius: BorderRadius.circular(10),
              border: Border.all(color: Colors.orange.shade300),
            ),
            child: Text(
              fbDown && sbDown
                  ? 'Cả Firebase và Supabase đang gián đoạn.'
                  : fbDown
                      ? 'Firebase đang gián đoạn — đang hiển thị dữ liệu từ Supabase dự phòng.'
                      : 'Supabase dự phòng đang gián đoạn — đang hiển thị dữ liệu từ Firebase.',
              style: TextStyle(fontSize: 12, color: Colors.orange.shade900),
            ),
          ),

        Expanded(
          child: _loading && _items.isEmpty
              ? const Center(child: CircularProgressIndicator())
              : _error != null && _items.isEmpty
                  ? Center(
                      child: Column(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          Text(_error!),
                          const SizedBox(height: 12),
                          FilledButton(
                            onPressed: () => _load(reset: true),
                            child: const Text('Thử lại'),
                          ),
                        ],
                      ),
                    )
                  : RefreshIndicator(
                      onRefresh: () => _load(reset: true),
                      child: _items.isEmpty
                          ? ListView(
                              children: const [
                                SizedBox(height: 80),
                                Center(child: Text('Không có sự kiện nào trong khoảng thời gian này.')),
                              ],
                            )
                          : ListView.builder(
                              padding: const EdgeInsets.all(16),
                              itemCount: _items.length + (_hasMore ? 1 : 0),
                              itemBuilder: (context, index) {
                                if (index == _items.length) {
                                  return Padding(
                                    padding: const EdgeInsets.symmetric(vertical: 12),
                                    child: OutlinedButton(
                                      onPressed: _loading
                                          ? null
                                          : () {
                                              _page += 1;
                                              _load();
                                            },
                                      child: const Text('Tải thêm'),
                                    ),
                                  );
                                }
                                final ev = _items[index];
                                return Card(
                                  margin: const EdgeInsets.only(bottom: 10),
                                  child: ListTile(
                                    leading: CircleAvatar(
                                      backgroundColor: ev.buzzerTriggered
                                          ? Colors.red.shade100
                                          : Colors.blue.shade100,
                                      child: Icon(
                                        ev.imageCommitted
                                            ? Icons.photo_camera_outlined
                                            : Icons.door_front_door_outlined,
                                        color: ev.buzzerTriggered
                                            ? Colors.red.shade700
                                            : Colors.blue.shade700,
                                      ),
                                    ),
                                    title: Text(
                                      'Cửa mở • ${ev.buzzerTriggered ? 'Còi ON' : 'Còi OFF'}',
                                      style: const TextStyle(fontWeight: FontWeight.w600),
                                    ),
                                    subtitle: Column(
                                      crossAxisAlignment: CrossAxisAlignment.start,
                                      children: [
                                        Text(_formatEventTime(ev)),
                                        const SizedBox(height: 2),
                                        Text(
                                          'Nguồn: ${ev.provider.toUpperCase()} • ${ev.imageCommitted ? 'Có ảnh' : 'Metadata-only'}',
                                          style: TextStyle(
                                            fontSize: 11,
                                            color: ev.provider == 'supabase'
                                                ? Colors.teal.shade700
                                                : Colors.blue.shade700,
                                          ),
                                        ),
                                      ],
                                    ),
                                    trailing: const Icon(Icons.chevron_right),
                                    onTap: () => Navigator.of(context).push(
                                      MaterialPageRoute(
                                        builder: (_) => EventDetailScreen(
                                          api: widget.api,
                                          event: ev,
                                        ),
                                      ),
                                    ),
                                  ),
                                );
                              },
                            ),
                    ),
        ),
      ],
    );
  }
}

class _FilterChip extends StatelessWidget {
  final String label;
  final bool selected;
  final VoidCallback onTap;

  const _FilterChip({
    required this.label,
    required this.selected,
    required this.onTap,
  });

  @override
  Widget build(BuildContext context) {
    return ChoiceChip(
      label: Text(label),
      selected: selected,
      onSelected: (_) => onTap(),
    );
  }
}
