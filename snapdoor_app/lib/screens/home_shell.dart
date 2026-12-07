import 'dart:async';
import 'dart:convert';
import 'package:firebase_messaging/firebase_messaging.dart';
import 'package:flutter/material.dart';
import 'package:flutter_local_notifications/flutter_local_notifications.dart';
import 'package:http/http.dart' as http;
import '../services/api_service.dart';
import 'event_detail_screen.dart';
import 'history_tab.dart';
import 'monitor_tab.dart';
import 'settings_tab.dart';

class HomeShell extends StatefulWidget {
  final DoorGuardApiService api;
  final VoidCallback onLoggedOut;

  const HomeShell({
    super.key,
    required this.api,
    required this.onLoggedOut,
  });

  @override
  State<HomeShell> createState() => _HomeShellState();
}

class _HomeShellState extends State<HomeShell> {
  int _currentIndex = 0;
  final FlutterLocalNotificationsPlugin _localNotif = FlutterLocalNotificationsPlugin();
  Timer? _pollTimer;
  Timer? _localDoorTimer;
  String? _lastSeenEventId;
  bool? _lastLocalDoorOpen;
  DateTime? _lastLocalAlertAt;
  bool _notifyEnabled = true;
  bool _hasLocalNotify = false;

  static const _titles = [
    'DoorGuard',
    'Lịch sử sự kiện',
    'Cài đặt',
  ];

  String get _deviceId => widget.api.session?.primaryDeviceId ?? 'esp32-door-01';

  @override
  void initState() {
    super.initState();
    _initFcm();
    _initLocalNotifications();
  }

  @override
  void dispose() {
    _pollTimer?.cancel();
    _localDoorTimer?.cancel();
    super.dispose();
  }

  Future<void> _initLocalNotifications() async {
    try {
      const androidInit = AndroidInitializationSettings('@mipmap/ic_launcher');
      await _localNotif.initialize(
        const InitializationSettings(android: androidInit),
        onDidReceiveNotificationResponse: (resp) async {
          final eventId = resp.payload;
          if (eventId == null || eventId.isEmpty || !mounted) return;
          try {
            final ev = await widget.api.getEventDetail(eventId);
            if (!mounted) return;
            Navigator.of(context).push(
              MaterialPageRoute(
                builder: (_) => EventDetailScreen(api: widget.api, event: ev),
              ),
            );
          } catch (_) {}
        },
      );
      await _localNotif
          .resolvePlatformSpecificImplementation<AndroidFlutterLocalNotificationsPlugin>()
          ?.requestNotificationsPermission();
    } catch (_) {}

    _pollTimer = Timer.periodic(const Duration(seconds: 5), (_) => _checkNewEvent());
    _checkNewEvent();
    _localDoorTimer = Timer.periodic(const Duration(seconds: 1), (_) => _checkLocalDoorAlert());
  }

  Future<void> _checkLocalDoorAlert() async {
    if (!mounted) return;
    try {
      final res = await http
          .get(Uri.http('10.174.105.48:81', '/status'))
          .timeout(const Duration(milliseconds: 900));
      if (res.statusCode != 200) return;
      final data = jsonDecode(res.body);
      if (data is! Map) return;
      if (data['notification_enabled'] is bool) {
        _notifyEnabled = data['notification_enabled'] as bool;
        _hasLocalNotify = true;
      }
      if (data['door_open'] is! bool) return;
      final isOpen = data['door_open'] as bool;
      final prev = _lastLocalDoorOpen;
      _lastLocalDoorOpen = isOpen;
      if (prev == false && isOpen == true) {
        if (!_notifyEnabled) return;
        final now = DateTime.now();
        if (_lastLocalAlertAt != null && now.difference(_lastLocalAlertAt!).inSeconds < 8) {
          return;
        }
        _lastLocalAlertAt = now;
        const androidDetails = AndroidNotificationDetails(
          'snapdoor_alerts',
          'Cảnh báo mở cửa',
          channelDescription: 'Thông báo tức thì khi phát hiện mở cửa',
          importance: Importance.max,
          priority: Priority.high,
        );
        await _localNotif.show(
          now.millisecondsSinceEpoch ~/ 1000,
          'Cảnh báo mở cửa!',
          'Phát hiện cửa vừa mở — đang tải ảnh lên Cloud...',
          const NotificationDetails(android: androidDetails),
        );
      }
    } catch (_) {}
  }

  Future<void> _checkNewEvent() async {
    if (!mounted) return;
    try {
      final ov = await widget.api.getOverview(_deviceId);
      if (!_hasLocalNotify) {
        _notifyEnabled = ov.desiredConfig.notifyEnabled;
      }
      final latest = ov.latestEvent;
      if (latest == null) return;
      if (_lastSeenEventId == null) {
        _lastSeenEventId = latest.eventId;
        return;
      }
      if (latest.eventId != _lastSeenEventId) {
        _lastSeenEventId = latest.eventId;
        if (!_notifyEnabled) return;
        const androidDetails = AndroidNotificationDetails(
          'snapdoor_alerts',
          'Cảnh báo mở cửa',
          channelDescription: 'Thông báo khi phát hiện mở cửa và có ảnh mới',
          importance: Importance.max,
          priority: Priority.high,
        );
        await _localNotif.show(
          latest.eventId.hashCode,
          'Cảnh báo mở cửa!',
          'Phát hiện sự kiện mới (${latest.eventId}) — chạm để xem ảnh',
          const NotificationDetails(android: androidDetails),
          payload: latest.eventId,
        );
      }
    } catch (_) {}
  }

  Future<void> _initFcm() async {
    try {
      final messaging = FirebaseMessaging.instance;
      await messaging.requestPermission();
      final token = await messaging.getToken();
      if (token != null && token.isNotEmpty) {
        await widget.api.registerFcmToken(token, _deviceId);
      }
      FirebaseMessaging.onMessageOpenedApp.listen((message) async {
        final eventId = message.data['event_id']?.toString();
        if (eventId == null || eventId.isEmpty || !mounted) return;
        try {
          final ev = await widget.api.getEventDetail(eventId);
          if (!mounted) return;
          Navigator.of(context).push(
            MaterialPageRoute(
              builder: (_) => EventDetailScreen(api: widget.api, event: ev),
            ),
          );
        } catch (_) {}
      });
    } catch (_) {
      // Safe fallback when running on emulator without Google Play Services or in tests
    }
  }

  @override
  Widget build(BuildContext context) {
    final pages = [
      MonitorTab(api: widget.api, deviceId: _deviceId),
      HistoryTab(api: widget.api, deviceId: _deviceId),
      SettingsTab(
        api: widget.api,
        deviceId: _deviceId,
        onLoggedOut: widget.onLoggedOut,
      ),
    ];

    return Scaffold(
      appBar: AppBar(
        title: Text(
          _titles[_currentIndex],
          style: const TextStyle(fontWeight: FontWeight.bold),
        ),
        centerTitle: false,
      ),
      body: pages[_currentIndex],
      bottomNavigationBar: NavigationBar(
        selectedIndex: _currentIndex,
        onDestinationSelected: (index) => setState(() => _currentIndex = index),
        destinations: const [
          NavigationDestination(
            icon: Icon(Icons.shield_outlined),
            selectedIcon: Icon(Icons.shield),
            label: 'Giám sát',
          ),
          NavigationDestination(
            icon: Icon(Icons.history_outlined),
            selectedIcon: Icon(Icons.history),
            label: 'Lịch sử',
          ),
          NavigationDestination(
            icon: Icon(Icons.settings_outlined),
            selectedIcon: Icon(Icons.settings),
            label: 'Cài đặt',
          ),
        ],
      ),
    );
  }
}
