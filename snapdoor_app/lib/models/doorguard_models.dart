class DeviceInfo {
  final String deviceId;
  final String name;

  const DeviceInfo({required this.deviceId, required this.name});

  factory DeviceInfo.fromJson(Map<String, dynamic> json) => DeviceInfo(
        deviceId: (json['device_id'] ?? '').toString(),
        name: (json['name'] ?? 'Cửa chính').toString(),
      );
}

class AuthSession {
  final String token;
  final String email;
  final List<DeviceInfo> devices;

  const AuthSession({
    required this.token,
    required this.email,
    required this.devices,
  });

  String get primaryDeviceId =>
      devices.isNotEmpty ? devices.first.deviceId : 'esp32-door-01';
}

class DeviceHeartbeat {
  final bool doorOpen;
  final bool armedApplied;
  final int appliedConfigVersion;
  final bool buzzerActive;
  final int pendingCount;
  final int lastSeen;
  final String streamUrl;
  final Map<String, dynamic> health;

  const DeviceHeartbeat({
    required this.doorOpen,
    required this.armedApplied,
    required this.appliedConfigVersion,
    required this.buzzerActive,
    required this.pendingCount,
    required this.lastSeen,
    this.streamUrl = '',
    required this.health,
  });

  factory DeviceHeartbeat.fromJson(Map<String, dynamic>? json) {
    if (json == null) {
      return const DeviceHeartbeat(
        doorOpen: false,
        armedApplied: false,
        appliedConfigVersion: 0,
        buzzerActive: false,
        pendingCount: 0,
        lastSeen: 0,
        streamUrl: '',
        health: {},
      );
    }
    return DeviceHeartbeat(
      doorOpen: json['door_open'] == true,
      armedApplied: json['armed_applied'] == true,
      appliedConfigVersion: (json['applied_config_version'] as num?)?.toInt() ?? 0,
      buzzerActive: json['buzzer_active'] == true,
      pendingCount: (json['pending_count'] as num?)?.toInt() ?? 0,
      lastSeen: (json['last_seen'] as num?)?.toInt() ?? 0,
      streamUrl: (json['stream_url'] ?? '').toString(),
      health: (json['health'] is Map)
          ? Map<String, dynamic>.from(json['health'] as Map)
          : const {},
    );
  }
}

class DeviceConfig {
  final int configVersion;
  final bool armed;
  final bool buzzerEnabled;
  final int buzzerDurationSec;
  final bool captureOnOpen;
  final bool notifyEnabled;
  final int heartbeatIntervalSec;

  const DeviceConfig({
    required this.configVersion,
    required this.armed,
    required this.buzzerEnabled,
    required this.buzzerDurationSec,
    required this.captureOnOpen,
    required this.notifyEnabled,
    required this.heartbeatIntervalSec,
  });

  factory DeviceConfig.fromJson(Map<String, dynamic>? json) {
    if (json == null) {
      return const DeviceConfig(
        configVersion: 1,
        armed: true,
        buzzerEnabled: true,
        buzzerDurationSec: 30,
        captureOnOpen: true,
        notifyEnabled: true,
        heartbeatIntervalSec: 30,
      );
    }
    return DeviceConfig(
      configVersion: (json['config_version'] as num?)?.toInt() ?? 1,
      armed: json['armed'] != false,
      buzzerEnabled: json['buzzer_enabled'] != false,
      buzzerDurationSec: (json['buzzer_duration_sec'] as num?)?.toInt() ?? 30,
      captureOnOpen: json['capture_on_open'] != false,
      notifyEnabled: json['notify_enabled'] != false,
      heartbeatIntervalSec: (json['heartbeat_interval_sec'] as num?)?.toInt() ?? 30,
    );
  }
}

class CloudHealth {
  final bool firebaseHealthy;
  final String firebaseMode;
  final bool supabaseHealthy;
  final String supabaseMode;

  const CloudHealth({
    required this.firebaseHealthy,
    required this.firebaseMode,
    required this.supabaseHealthy,
    required this.supabaseMode,
  });

  factory CloudHealth.fromJson(Map<String, dynamic>? json) {
    final fb = (json?['firebase'] is Map) ? json!['firebase'] as Map : const {};
    final sb = (json?['supabase'] is Map) ? json!['supabase'] as Map : const {};
    return CloudHealth(
      firebaseHealthy: fb['healthy'] != false,
      firebaseMode: (fb['mode'] ?? 'local-staging').toString(),
      supabaseHealthy: sb['healthy'] != false,
      supabaseMode: (sb['mode'] ?? 'local-staging').toString(),
    );
  }
}

class DoorEvent {
  final String eventId;
  final String deviceId;
  final String bootId;
  final String eventType;
  final bool doorOpen;
  final bool armed;
  final bool buzzerTriggered;
  final int? timestamp;
  final bool timeValid;
  final String imageStatus;
  final bool imageCommitted;
  final String provider;

  const DoorEvent({
    required this.eventId,
    required this.deviceId,
    required this.bootId,
    required this.eventType,
    required this.doorOpen,
    required this.armed,
    required this.buzzerTriggered,
    required this.timestamp,
    required this.timeValid,
    required this.imageStatus,
    required this.imageCommitted,
    required this.provider,
  });

  factory DoorEvent.fromJson(Map<String, dynamic> json) => DoorEvent(
        eventId: (json['event_id'] ?? '').toString(),
        deviceId: (json['device_id'] ?? '').toString(),
        bootId: (json['boot_id'] ?? 'unknown').toString(),
        eventType: (json['event_type'] ?? 'DOOR_OPEN').toString(),
        doorOpen: json['door_open'] != false,
        armed: json['armed'] == true,
        buzzerTriggered: json['buzzer_triggered'] == true,
        timestamp: (json['timestamp'] as num?)?.toInt(),
        timeValid: json['time_valid'] == true,
        imageStatus: (json['image_status'] ?? 'none').toString(),
        imageCommitted: json['image_committed'] == true,
        provider: (json['provider'] ?? 'firebase').toString(),
      );
}

class DeviceOverview {
  final String deviceId;
  final bool deviceOnline;
  final DeviceHeartbeat heartbeat;
  final DeviceConfig desiredConfig;
  final bool pendingConfigSync;
  final CloudHealth cloudHealth;
  final Map<String, String> sourcesStatus;
  final DoorEvent? latestEvent;

  const DeviceOverview({
    required this.deviceId,
    required this.deviceOnline,
    required this.heartbeat,
    required this.desiredConfig,
    required this.pendingConfigSync,
    required this.cloudHealth,
    required this.sourcesStatus,
    required this.latestEvent,
  });

  factory DeviceOverview.fromJson(Map<String, dynamic> json) {
    final sources = <String, String>{};
    if (json['sources_status'] is Map) {
      (json['sources_status'] as Map).forEach((k, v) {
        sources[k.toString()] = v.toString();
      });
    }
    return DeviceOverview(
      deviceId: (json['device_id'] ?? 'esp32-door-01').toString(),
      deviceOnline: json['device_online'] == true,
      heartbeat: DeviceHeartbeat.fromJson(
        json['heartbeat'] is Map ? Map<String, dynamic>.from(json['heartbeat'] as Map) : null,
      ),
      desiredConfig: DeviceConfig.fromJson(
        json['desired_config'] is Map ? Map<String, dynamic>.from(json['desired_config'] as Map) : null,
      ),
      pendingConfigSync: json['pending_config_sync'] == true,
      cloudHealth: CloudHealth.fromJson(
        json['cloud_health'] is Map ? Map<String, dynamic>.from(json['cloud_health'] as Map) : null,
      ),
      sourcesStatus: sources,
      latestEvent: json['latest_event'] is Map
          ? DoorEvent.fromJson(Map<String, dynamic>.from(json['latest_event'] as Map))
          : null,
    );
  }
}

class EventPage {
  final List<DoorEvent> items;
  final int total;
  final bool hasMore;
  final Map<String, String> sourcesStatus;

  const EventPage({
    required this.items,
    required this.total,
    required this.hasMore,
    required this.sourcesStatus,
  });

  factory EventPage.fromJson(Map<String, dynamic> json) {
    final rawItems = (json['items'] is List) ? json['items'] as List : const [];
    final sources = <String, String>{};
    if (json['sources_status'] is Map) {
      (json['sources_status'] as Map).forEach((k, v) {
        sources[k.toString()] = v.toString();
      });
    }
    return EventPage(
      items: rawItems
          .whereType<Map>()
          .map((e) => DoorEvent.fromJson(Map<String, dynamic>.from(e)))
          .toList(),
      total: (json['total'] as num?)?.toInt() ?? 0,
      hasMore: json['has_more'] == true,
      sourcesStatus: sources,
    );
  }
}

class RemoteCommand {
  final String commandId;
  final String type;
  final String status; // pending | succeeded | failed | locked | expired
  final String? errorCode;
  final String? message;
  final String? resultEventId;
  final int expiresAt;

  const RemoteCommand({
    required this.commandId,
    required this.type,
    required this.status,
    required this.errorCode,
    required this.message,
    required this.resultEventId,
    required this.expiresAt,
  });

  factory RemoteCommand.fromJson(Map<String, dynamic> json) => RemoteCommand(
        commandId: (json['command_id'] ?? '').toString(),
        type: (json['type'] ?? '').toString(),
        status: (json['status'] ?? 'pending').toString(),
        errorCode: json['error_code']?.toString(),
        message: json['message']?.toString(),
        resultEventId: json['result_event_id']?.toString(),
        expiresAt: (json['expires_at'] as num?)?.toInt() ?? 0,
      );
}
