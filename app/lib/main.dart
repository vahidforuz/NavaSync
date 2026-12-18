import 'package:flutter/material.dart';

import 'src/project/project_file.dart';
import 'src/state/app_state.dart';
import 'src/state/log.dart';
import 'src/ui/app_scope.dart';
import 'src/ui/responsive/form_factor.dart';
import 'src/ui/responsive/responsive_scope.dart';
import 'src/ui/theme.dart';
import 'src/ui/workspace.dart';

void main(List<String> args) {
  WidgetsFlutterBinding.ensureInitialized();
  final state = AppState();
  runApp(NavaSyncApp(state: state));
  // A score or a project (*.nvsproj) given on the command line is opened at
  // start-up.
  if (args.isNotEmpty) {
    final path = args.first;
    WidgetsBinding.instance.addPostFrameCallback((_) async {
      if (path.endsWith('.$kProjectExtension')) {
        try {
          await state.openProject(path);
        } on ProjectException catch (e) {
          state.lastError = e.message;
          state.addLog(LogLevel.error, 'app', e.message);
          state.notifyListeners();
        }
      } else {
        await state.openDocument(path);
      }
    });
  }
}

class NavaSyncApp extends StatelessWidget {
  const NavaSyncApp({
    super.key,
    required this.state,
    this.dialogs = const FileDialogs(),
  });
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
          // The interface is English only, whatever the system language.
          locale: const Locale('en'),
          supportedLocales: const [Locale('en')],
          theme: buildTheme(Brightness.light),
          darkTheme: buildTheme(Brightness.dark),
          themeMode: state.themeMode,
          // Touch-sized windows (tablet and phone widths) get standard
          // density and 48 dp tap targets in every route, sheets and
          // dialogs included; the desktop keeps its compact density.
          builder: (context, child) => LayoutBuilder(
            builder: (context, box) {
              final form = FormFactor.of(box.biggest);
              final theme = Theme.of(context);
              return ResponsiveScope(
                formFactor: form,
                child: form.touchFirst
                    ? Theme(
                        data: theme.copyWith(
                          visualDensity: VisualDensity.standard,
                          materialTapTargetSize: MaterialTapTargetSize.padded,
                        ),
                        child: child!,
                      )
                    : child!,
              );
            },
          ),
          home: const Workspace(),
        ),
      ),
    );
  }
}
