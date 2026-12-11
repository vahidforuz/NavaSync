import 'package:flutter/material.dart';

import 'src/state/app_state.dart';
import 'src/ui/app_scope.dart';
import 'src/ui/theme.dart';
import 'src/ui/workspace.dart';

void main(List<String> args) {
  WidgetsFlutterBinding.ensureInitialized();
  final state = AppState();
  runApp(NavaSyncApp(state: state));
  // A score or project given on the command line is opened at start-up.
  if (args.isNotEmpty) {
    WidgetsBinding.instance.addPostFrameCallback((_) => state.openDocument(args.first));
  }
}

class NavaSyncApp extends StatelessWidget {
  const NavaSyncApp({super.key, required this.state, this.dialogs = const FileDialogs()});
  final AppState state;
  final FileDialogs dialogs;

  @override
  Widget build(BuildContext context) {
    return AppScope(
      state: state,
      dialogs: dialogs,
      child: ListenableBuilder(
        listenable: state,
        builder: (context, _) => MaterialApp(
          title: 'NavaSync',
          debugShowCheckedModeBanner: false,
          theme: buildTheme(Brightness.light),
          darkTheme: buildTheme(Brightness.dark),
          themeMode: state.themeMode,
          home: const Workspace(),
        ),
      ),
    );
  }
}
