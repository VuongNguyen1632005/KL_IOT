import 'dart:convert';
import 'package:http/http.dart' as http;
import '../models/doorguard_models.dart';

class ApiException implements Exception {
  final int statusCode;
  final String message;

  const ApiException(this.statusCode, this.message);

  @override
  String toString() => 'ApiException($statusCode): $message';
}

class DoorGuardApiService {
  String baseUrl;
  AuthSession? session;

  DoorGuardApiService({this.baseUrl = 'https://snapdoor-backend.onrender.com'});

  Map<String, String> get authHeaders => {
        'Content-Type': 'application/json',
        if (session != null) 'Authorization': 'Bearer ${session!.token}',
      };

  Uri _uri(String path, [Map<String, String>? query]) {
    final cleanBase = baseUrl.endsWith('/') ? baseUrl.substring(0, baseUrl.length - 1) : baseUrl;
    return Uri.parse('$cleanBase$path').replace(queryParameters: query);
  }

  Map<String, dynamic> _decodeJson(http.Response res) {
    final body = res.body.isEmpty ? <String, dynamic>{} : jsonDecode(res.body);
    if (res.statusCode >= 200 && res.statusCode < 300) {
      return body is Map<String, dynamic> ? body : <String, dynamic>{};
    }
    final err = (body is Map && body['error'] != null) ? body['error'].toString() : 'HTTP ${res.statusCode}';
    throw ApiException(res.statusCode, err);
  }

  Future<AuthSession> login({required String email, required String password}) async {
    final res = await http
        .post(
          _uri('/api/auth/login'),
          headers: const {'Content-Type': 'application/json'},
          body: jsonEncode({'email': email.trim(), 'password': password}),
        )
        .timeout(const Duration(seconds: 10));
    final data = _decodeJson(res);
    final rawDevices = (data['devices'] is List) ? data['devices'] as List : const [];
    final s = AuthSession(
      token: (data['token'] ?? '').toString(),
      email: (data['user'] is Map ? data['user']['email'] : email).toString(),
      devices: rawDevices
          .whereType<Map>()
          .map((d) => DeviceInfo.fromJson(Map<String, dynamic>.from(d)))
          .toList(),
    );
    session = s;
    return s;
  }

  Future<void> logout() async {
    try {
      if (session != null) {
        await http
            .post(_uri('/api/auth/logout'), headers: authHeaders)
            .timeout(const Duration(seconds: 5));
      }
    } finally {
      session = null;
    }
  }

  Future<DeviceOverview> getOverview(String deviceId) async {
    final res = await http
        .get(_uri('/api/app/devices/$deviceId/overview'), headers: authHeaders)
        .timeout(const Duration(seconds: 10));
    return DeviceOverview.fromJson(_decodeJson(res));
  }

  Future<EventPage> getEvents(
    String deviceId, {
    String range = 'all',
    int page = 1,
    int limit = 20,
  }) async {
    final res = await http
        .get(
          _uri('/api/app/devices/$deviceId/events', {
            'range': range,
            'page': '$page',
            'limit': '$limit',
          }),
          headers: authHeaders,
        )
        .timeout(const Duration(seconds: 10));
    return EventPage.fromJson(_decodeJson(res));
  }

  Future<DoorEvent> getEventDetail(String eventId) async {
    final res = await http
        .get(_uri('/api/app/events/$eventId'), headers: authHeaders)
        .timeout(const Duration(seconds: 10));
    return DoorEvent.fromJson(_decodeJson(res));
  }

  String eventImageUrl(String eventId) => _uri('/api/app/events/$eventId/image').toString();

  Future<DeviceConfig> updateConfig(
    String deviceId, {
    bool? armed,
    bool? buzzerEnabled,
    int? buzzerDurationSec,
    bool? notifyEnabled,
  }) async {
    final payload = <String, dynamic>{
      if (armed != null) 'armed': armed,
      if (buzzerEnabled != null) 'buzzer_enabled': buzzerEnabled,
      if (buzzerDurationSec != null) 'buzzer_duration_sec': buzzerDurationSec,
      if (notifyEnabled != null) 'notify_enabled': notifyEnabled,
    };
    final res = await http
        .put(
          _uri('/api/app/devices/$deviceId/config'),
          headers: authHeaders,
          body: jsonEncode(payload),
        )
        .timeout(const Duration(seconds: 10));
    final data = _decodeJson(res);
    return DeviceConfig.fromJson(
      data['desired_config'] is Map ? Map<String, dynamic>.from(data['desired_config'] as Map) : null,
    );
  }

  Future<RemoteCommand> createCommand(String deviceId, String type) async {
    final res = await http
        .post(
          _uri('/api/app/devices/$deviceId/commands'),
          headers: authHeaders,
          body: jsonEncode({'type': type}),
        )
        .timeout(const Duration(seconds: 10));
    return RemoteCommand.fromJson(_decodeJson(res));
  }

  Future<RemoteCommand> getCommand(String deviceId, String commandId) async {
    final res = await http
        .get(_uri('/api/app/devices/$deviceId/commands/$commandId'), headers: authHeaders)
        .timeout(const Duration(seconds: 10));
    return RemoteCommand.fromJson(_decodeJson(res));
  }

  Future<void> registerFcmToken(String token, String deviceId) async {
    await http
        .post(
          _uri('/api/app/fcm/token'),
          headers: authHeaders,
          body: jsonEncode({'token': token, 'device_id': deviceId}),
        )
        .timeout(const Duration(seconds: 8));
  }

  Future<void> simulateOutage({bool? firebase, bool? supabase}) async {
    final res = await http
        .post(
          _uri('/api/dev/simulate-outage'),
          headers: authHeaders,
          body: jsonEncode({
            if (firebase != null) 'firebase': firebase,
            if (supabase != null) 'supabase': supabase,
          }),
        )
        .timeout(const Duration(seconds: 8));
    _decodeJson(res);
  }

  Future<void> simulateEsp32Sync(String deviceId) async {
    final res = await http
        .post(
          _uri('/api/dev/simulate-esp32-sync'),
          headers: authHeaders,
          body: jsonEncode({'device_id': deviceId}),
        )
        .timeout(const Duration(seconds: 8));
    _decodeJson(res);
  }
}
