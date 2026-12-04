import 'package:flutter/material.dart';

class HomeShell extends StatefulWidget {
  const HomeShell({super.key});

  @override
  State<HomeShell> createState() => _HomeShellState();
}

class _HomeShellState extends State<HomeShell> {
  int _currentIndex = 0;

  static const _titles = [
    'SnapDoor - Tổng quan',
    'Lịch sử cảnh báo',
    'Camera trực tiếp',
  ];

  @override
  Widget build(BuildContext context) {
    final pages = [
      const _PlaceholderTab(
        icon: Icons.shield_outlined,
        title: 'Dashboard & Điều khiển',
        subtitle: 'Trạng thái cửa MC-38, nút Arm/Disarm và Bật/Tắt còi (Giai đoạn 2)',
      ),
      const _PlaceholderTab(
        icon: Icons.notifications_active_outlined,
        title: 'Lịch sử cảnh báo',
        subtitle: 'Danh sách sự kiện mở cửa & ảnh chụp từ Firebase Storage (Giai đoạn 3)',
      ),
      const _PlaceholderTab(
        icon: Icons.videocam_outlined,
        title: 'Live Stream ESP32-CAM',
        subtitle: 'Xem video MJPEG trực tiếp từ ESP32-CAM (Giai đoạn 4)',
      ),
    ];

    return Scaffold(
      appBar: AppBar(
        title: Text(_titles[_currentIndex]),
        centerTitle: true,
      ),
      body: pages[_currentIndex],
      bottomNavigationBar: NavigationBar(
        selectedIndex: _currentIndex,
        onDestinationSelected: (index) => setState(() => _currentIndex = index),
        destinations: const [
          NavigationDestination(
            icon: Icon(Icons.dashboard_outlined),
            selectedIcon: Icon(Icons.dashboard),
            label: 'Tổng quan',
          ),
          NavigationDestination(
            icon: Icon(Icons.notifications_outlined),
            selectedIcon: Icon(Icons.notifications),
            label: 'Cảnh báo',
          ),
          NavigationDestination(
            icon: Icon(Icons.videocam_outlined),
            selectedIcon: Icon(Icons.videocam),
            label: 'Live Cam',
          ),
        ],
      ),
    );
  }
}

class _PlaceholderTab extends StatelessWidget {
  final IconData icon;
  final String title;
  final String subtitle;

  const _PlaceholderTab({
    required this.icon,
    required this.title,
    required this.subtitle,
  });

  @override
  Widget build(BuildContext context) {
    return Center(
      child: Padding(
        padding: const EdgeInsets.all(24),
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            Icon(icon, size: 64, color: Theme.of(context).colorScheme.primary),
            const SizedBox(height: 16),
            Text(title, style: Theme.of(context).textTheme.titleLarge),
            const SizedBox(height: 8),
            Text(
              subtitle,
              textAlign: TextAlign.center,
              style: Theme.of(context).textTheme.bodyMedium,
            ),
          ],
        ),
      ),
    );
  }
}
