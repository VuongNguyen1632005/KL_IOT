import 'package:flutter_test/flutter_test.dart';
import 'package:snapdoor_app/main.dart';

void main() {
  testWidgets('DoorGuard renders LoginScreen on launch', (WidgetTester tester) async {
    await tester.pumpWidget(const DoorGuardApp());
    expect(find.text('DoorGuard'), findsOneWidget);
    expect(find.text('Đăng nhập'), findsOneWidget);
  });
}
