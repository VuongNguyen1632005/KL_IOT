import 'package:firebase_messaging/firebase_messaging.dart';
import 'package:flutter/material.dart';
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
