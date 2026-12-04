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
    if (reset) _page = 1;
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
        Padding(
          padding: const EdgeInsets.fromLTRB(16, 8, 16, 10),
          child: Row(
            children: [
              _PillFilter(
                label: 'Hôm nay',
                selected: _range == 'today',
                onTap: () {
                  setState(() => _range = 'today');
                  _load(reset: true);
                },
              ),
              const SizedBox(width: 8),
              _PillFilter(
                label: '7 ngày',
                selected: _range == '7d',
                onTap: () {
                  setState(() => _range = '7d');
                  _load(reset: true);
                },
              ),
              const SizedBox(width: 8),
              _PillFilter(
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
            margin: const EdgeInsets.fromLTRB(16, 0, 16, 8),
            padding: const EdgeInsets.all(12),
            decoration: BoxDecoration(
              color: const Color(0xFFFFF7ED),
              borderRadius: BorderRadius.circular(14),
              border: Border.all(color: const Color(0xFFFDBA74)),
            ),
            child: Text(
              fbDown && sbDown
                  ? 'Cả Firebase và Supabase đang gián đoạn.'
                  : fbDown
                      ? 'Firebase đang gián đoạn — đang hiển thị dữ liệu từ Supabase dự phòng.'
                      : 'Supabase dự phòng đang gián đoạn — đang hiển thị dữ liệu từ Firebase.',
              style: const TextStyle(fontSize: 12, fontWeight: FontWeight.w600, color: Color(0xFF9A3412)),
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
                          : ListView.separated(
                              padding: const EdgeInsets.fromLTRB(16, 4, 16, 24),
                              itemCount: _items.length + (_hasMore ? 1 : 0),
                              separatorBuilder: (_, _) => const SizedBox(height: 10),
                              itemBuilder: (context, index) {
                                if (index == _items.length) {
                                  return OutlinedButton(
                                    onPressed: _loading
                                        ? null
                                        : () {
                                            _page += 1;
                                            _load();
                                          },
                                    child: const Text('Tải thêm'),
                                  );
                                }
                                final ev = _items[index];
                                final isSupabase = ev.provider == 'supabase';
                                return Card(
                                  child: InkWell(
                                    borderRadius: BorderRadius.circular(20),
                                    onTap: () => Navigator.of(context).push(
                                      MaterialPageRoute(
                                        builder: (_) => EventDetailScreen(api: widget.api, event: ev),
                                      ),
                                    ),
                                    child: Padding(
                                      padding: const EdgeInsets.all(14),
                                      child: Row(
                                        children: [
                                          Stack(
                                            children: [
                                              Container(
                                                width: 52,
                                                height: 52,
                                                decoration: BoxDecoration(
                                                  color: const Color(0xFF0F172A),
                                                  borderRadius: BorderRadius.circular(14),
                                                ),
                                                child: Icon(
                                                  ev.imageCommitted
                                                      ? Icons.photo_camera_rounded
                                                      : Icons.door_front_door_rounded,
                                                  color: Colors.white,
                                                  size: 24,
                                                ),
                                              ),
                                              Positioned(
                                                right: -1,
                                                bottom: -1,
                                                child: Container(
                                                  width: 14,
                                                  height: 14,
                                                  decoration: BoxDecoration(
                                                    shape: BoxShape.circle,
                                                    color: ev.buzzerTriggered
                                                        ? const Color(0xFFDC2626)
                                                        : const Color(0xFF16A34A),
                                                    border: Border.all(color: Colors.white, width: 2),
                                                  ),
                                                ),
                                              ),
                                            ],
                                          ),
                                          const SizedBox(width: 14),
                                          Expanded(
                                            child: Column(
                                              crossAxisAlignment: CrossAxisAlignment.start,
                                              children: [
                                                Text(
                                                  'Cửa mở • ${ev.buzzerTriggered ? 'Còi ON' : 'Còi OFF'}',
                                                  style: const TextStyle(
                                                    fontSize: 15,
                                                    fontWeight: FontWeight.w700,
                                                    color: Color(0xFF0F172A),
                                                  ),
                                                ),
                                                const SizedBox(height: 4),
                                                Text(
                                                  _formatEventTime(ev),
                                                  style: const TextStyle(fontSize: 12, color: Color(0xFF64748B)),
                                                ),
                                                const SizedBox(height: 6),
                                                Row(
                                                  children: [
                                                    Container(
                                                      padding: const EdgeInsets.symmetric(horizontal: 7, vertical: 2),
                                                      decoration: BoxDecoration(
                                                        color: isSupabase
                                                            ? const Color(0xFFCCFBF1)
                                                            : const Color(0xFFDBEAFE),
                                                        borderRadius: BorderRadius.circular(6),
                                                      ),
                                                      child: Text(
                                                        ev.provider.toUpperCase(),
                                                        style: TextStyle(
                                                          fontSize: 10,
                                                          fontWeight: FontWeight.w800,
                                                          color: isSupabase
                                                              ? const Color(0xFF0F766E)
                                                              : const Color(0xFF1D4ED8),
                                                        ),
                                                      ),
                                                    ),
                                                    const SizedBox(width: 6),
                                                    Text(
                                                      ev.imageCommitted ? 'Có ảnh JPEG' : 'Metadata-only',
                                                      style: const TextStyle(fontSize: 11, color: Color(0xFF94A3B8)),
                                                    ),
                                                  ],
                                                ),
                                              ],
                                            ),
                                          ),
                                          const Icon(Icons.chevron_right_rounded, color: Color(0xFF94A3B8)),
                                        ],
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

class _PillFilter extends StatelessWidget {
  final String label;
  final bool selected;
  final VoidCallback onTap;

  const _PillFilter({
    required this.label,
    required this.selected,
    required this.onTap,
  });

  @override
  Widget build(BuildContext context) {
    return GestureDetector(
      onTap: onTap,
      child: AnimatedContainer(
        duration: const Duration(milliseconds: 160),
        padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 9),
        decoration: BoxDecoration(
          color: selected ? const Color(0xFF1967D2) : Colors.white,
          borderRadius: BorderRadius.circular(24),
          border: Border.all(
            color: selected ? const Color(0xFF1967D2) : const Color(0xFFE2E8F0),
          ),
        ),
        child: Text(
          label,
          style: TextStyle(
            fontSize: 13,
            fontWeight: FontWeight.w700,
            color: selected ? Colors.white : const Color(0xFF475569),
          ),
        ),
      ),
    );
  }
}
