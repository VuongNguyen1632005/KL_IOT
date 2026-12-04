import 'dart:async';
import 'dart:typed_data';
import 'package:flutter/material.dart';
import 'package:http/http.dart' as http;

class LiveCameraScreen extends StatefulWidget {
  final String initialStreamUrl;

  const LiveCameraScreen({
    super.key,
    this.initialStreamUrl = '',
  });

  @override
  State<LiveCameraScreen> createState() => _LiveCameraScreenState();
}

class _LiveCameraScreenState extends State<LiveCameraScreen> {
  late final TextEditingController _urlCtrl;
  http.Client? _client;
  StreamSubscription<List<int>>? _subscription;

  Uint8List? _currentFrame;
  bool _connecting = false;
  bool _streaming = false;
  String? _error;
  int _fps = 0;
  int _framesInWindow = 0;
  Timer? _fpsTimer;

  @override
  void initState() {
    super.initState();
    _urlCtrl = TextEditingController(
      text: widget.initialStreamUrl.isNotEmpty
          ? widget.initialStreamUrl
          : 'http://192.168.1.100:81/stream',
    );
    if (widget.initialStreamUrl.isNotEmpty) {
      WidgetsBinding.instance.addPostFrameCallback((_) => _startStream());
    }
  }

  @override
  void dispose() {
    _stopStream();
    _urlCtrl.dispose();
    super.dispose();
  }

  Future<void> _startStream() async {
    _stopStream();
    final rawUrl = _urlCtrl.text.trim();
    final uri = Uri.tryParse(rawUrl);
    if (uri == null || !uri.hasScheme) {
      setState(() => _error = 'URL không hợp lệ (ví dụ: http://192.168.1.100:81/stream)');
      return;
    }

    setState(() {
      _connecting = true;
      _streaming = false;
      _error = null;
      _fps = 0;
      _framesInWindow = 0;
    });

    final client = http.Client();
    _client = client;

    try {
      final request = http.Request('GET', uri);
      final response = await client.send(request).timeout(const Duration(seconds: 10));
      if (response.statusCode < 200 || response.statusCode >= 300) {
        throw Exception('ESP32-CAM trả về HTTP ${response.statusCode}');
      }

      if (!mounted) {
        client.close();
        return;
      }

      setState(() {
        _connecting = false;
        _streaming = true;
      });

      _fpsTimer = Timer.periodic(const Duration(seconds: 1), (_) {
        if (!mounted) return;
        setState(() {
          _fps = _framesInWindow;
          _framesInWindow = 0;
        });
      });

      // Parse raw MJPEG stream by JPEG SOI (0xFF 0xD8) and EOI (0xFF 0xD9) markers
      final buffer = <int>[];
      int soiIndex = -1;

      _subscription = response.stream.listen(
        (chunk) {
          buffer.addAll(chunk);
          // Prevent unbounded memory growth if stream is corrupted
          if (buffer.length > 2 * 1024 * 1024) {
            buffer.clear();
            soiIndex = -1;
            return;
          }

          while (true) {
            if (soiIndex == -1) {
              for (int i = 0; i < buffer.length - 1; i++) {
                if (buffer[i] == 0xFF && buffer[i + 1] == 0xD8) {
                  soiIndex = i;
                  break;
                }
              }
              if (soiIndex == -1) {
                if (buffer.length > 1) {
                  buffer.removeRange(0, buffer.length - 1);
                }
                break;
              }
              if (soiIndex > 0) {
                buffer.removeRange(0, soiIndex);
                soiIndex = 0;
              }
            }

            int eoiIndex = -1;
            for (int i = 2; i < buffer.length - 1; i++) {
              if (buffer[i] == 0xFF && buffer[i + 1] == 0xD9) {
                eoiIndex = i + 2;
                break;
              }
            }

            if (eoiIndex == -1) break;

            final frame = Uint8List.fromList(buffer.sublist(0, eoiIndex));
            buffer.removeRange(0, eoiIndex);
            soiIndex = -1;
            _framesInWindow++;

            if (mounted) {
              setState(() => _currentFrame = frame);
            }
          }
        },
        onError: (Object err) {
          if (mounted) {
            setState(() {
              _streaming = false;
              _connecting = false;
              _error = 'Mất kết nối luồng camera: $err';
            });
          }
        },
        onDone: () {
          if (mounted) {
            setState(() {
              _streaming = false;
              _connecting = false;
            });
          }
        },
        cancelOnError: true,
      );
    } catch (e) {
      if (mounted) {
        setState(() {
          _connecting = false;
          _streaming = false;
          _error = 'Không thể kết nối ESP32-CAM: $e';
        });
      }
      client.close();
      _client = null;
    }
  }

  void _stopStream() {
    _fpsTimer?.cancel();
    _fpsTimer = null;
    _subscription?.cancel();
    _subscription = null;
    _client?.close();
    _client = null;
    if (mounted) {
      setState(() {
        _connecting = false;
        _streaming = false;
        _fps = 0;
      });
    }
  }

  @override
  Widget build(BuildContext context) {
    final cs = Theme.of(context).colorScheme;
    return Scaffold(
      appBar: AppBar(
        title: const Text('Camera trực tiếp (ESP32-CAM)'),
      ),
      body: ListView(
        padding: const EdgeInsets.all(16),
        children: [
          // Video viewport
          ClipRRect(
            borderRadius: BorderRadius.circular(20),
            child: Container(
              height: 260,
              color: const Color(0xFF0F172A),
              child: Stack(
                fit: StackFit.expand,
                children: [
                  if (_currentFrame != null)
                    Image.memory(
                      _currentFrame!,
                      fit: BoxFit.contain,
                      gaplessPlayback: true,
                    )
                  else
                    Center(
                      child: Padding(
                        padding: const EdgeInsets.all(24),
                        child: Column(
                          mainAxisSize: MainAxisSize.min,
                          children: [
                            Icon(
                              _connecting ? Icons.wifi_tethering_rounded : Icons.videocam_off_outlined,
                              size: 48,
                              color: Colors.white54,
                            ),
                            const SizedBox(height: 10),
                            Text(
                              _connecting
                                  ? 'Đang kết nối luồng MJPEG...'
                                  : 'Chưa kết nối camera trực tiếp',
                              style: const TextStyle(color: Colors.white70),
                            ),
                          ],
                        ),
                      ),
                    ),
                  if (_streaming)
                    Positioned(
                      top: 12,
                      left: 12,
                      child: Container(
                        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 4),
                        decoration: BoxDecoration(
                          color: const Color(0xFFDC2626),
                          borderRadius: BorderRadius.circular(8),
                        ),
                        child: Text(
                          '● LIVE • $_fps FPS',
                          style: const TextStyle(
                            color: Colors.white,
                            fontSize: 11,
                            fontWeight: FontWeight.w800,
                          ),
                        ),
                      ),
                    ),
                ],
              ),
            ),
          ),
          const SizedBox(height: 16),

          if (_error != null) ...[
            Container(
              padding: const EdgeInsets.all(12),
              decoration: BoxDecoration(
                color: cs.errorContainer,
                borderRadius: BorderRadius.circular(12),
              ),
              child: Text(
                _error!,
                style: TextStyle(color: cs.onErrorContainer, fontSize: 13),
              ),
            ),
            const SizedBox(height: 16),
          ],

          Card(
            child: Padding(
              padding: const EdgeInsets.all(16),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  const Text(
                    'ĐỊA CHỈ LUỒNG ESP32-CAM (MJPEG)',
                    style: TextStyle(
                      fontSize: 12,
                      fontWeight: FontWeight.w700,
                      color: Color(0xFF64748B),
                    ),
                  ),
                  const SizedBox(height: 10),
                  TextField(
                    controller: _urlCtrl,
                    decoration: const InputDecoration(
                      hintText: 'http://192.168.1.100:81/stream',
                      prefixIcon: Icon(Icons.link_rounded),
                      border: OutlineInputBorder(),
                    ),
                  ),
                  const SizedBox(height: 14),
                  FilledButton.icon(
                    onPressed: _connecting ? null : (_streaming ? _stopStream : _startStream),
                    icon: Icon(_streaming ? Icons.stop_rounded : Icons.play_arrow_rounded),
                    label: Text(
                      _connecting
                          ? 'Đang kết nối...'
                          : (_streaming ? 'Ngắt kết nối' : 'Xem trực tiếp'),
                    ),
                    style: FilledButton.styleFrom(
                      backgroundColor: _streaming ? const Color(0xFFDC2626) : const Color(0xFF1967D2),
                      padding: const EdgeInsets.symmetric(vertical: 14),
                      shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(14)),
                    ),
                  ),
                ],
              ),
            ),
          ),
          const SizedBox(height: 12),
          const Text(
            'Lưu ý: Điện thoại và ESP32-CAM nên dùng chung mạng Wi-Fi LAN (hoặc dùng URL tunnel HTTPS) để xem MJPEG ổn định.',
            style: TextStyle(fontSize: 12, color: Color(0xFF64748B)),
          ),
        ],
      ),
    );
  }
}
