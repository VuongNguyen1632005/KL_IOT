import 'package:firebase_core/firebase_core.dart';
import 'package:flutter/material.dart';
import 'screens/home_shell.dart';
import 'screens/login_screen.dart';
import 'services/api_service.dart';

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  try {
    await Firebase.initializeApp();
  } catch (_) {
    // Allows running in local/test environments without native Firebase options
  }
  runApp(const DoorGuardApp());
}

class DoorGuardApp extends StatefulWidget {
  const DoorGuardApp({super.key});

  @override
  State<DoorGuardApp> createState() => _DoorGuardAppState();
}

class _DoorGuardAppState extends State<DoorGuardApp> {
  final DoorGuardApiService _api = DoorGuardApiService();
  bool _loggedIn = false;

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'DoorGuard • SnapDoor IoT',
      debugShowCheckedModeBanner: false,
      theme: ThemeData(
        colorScheme: ColorScheme.fromSeed(
          seedColor: const Color(0xFF1565C0),
          brightness: Brightness.light,
        ),
        useMaterial3: true,
      ),
      darkTheme: ThemeData(
        colorScheme: ColorScheme.fromSeed(
          seedColor: const Color(0xFF1565C0),
          brightness: Brightness.dark,
        ),
        useMaterial3: true,
      ),
      themeMode: ThemeMode.system,
      home: _loggedIn
          ? HomeShell(
              api: _api,
              onLoggedOut: () => setState(() => _loggedIn = false),
            )
          : LoginScreen(
              api: _api,
              onLoginSuccess: () => setState(() => _loggedIn = true),
            ),
    );
  }
}
