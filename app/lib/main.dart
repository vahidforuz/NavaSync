import 'package:flutter/foundation.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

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
        await state.importScore(path);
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
          title: 'MaestroVision',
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
              return MobileSystemInsets(
                child: ResponsiveScope(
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
                ),
              );
            },
          ),
          home: const Workspace(),
        ),
      ),
    );
  }
}

/// Keeps every route clear of the Android (and iOS) status bar and display
/// cutouts. The system draws the app edge to edge, so content that does not
/// consume the top inset itself would otherwise sit under the status bar.
/// The strip behind the status bar takes the colour of the top bars, with
/// status bar icons that contrast with it. Desktop platforms are unchanged.
class MobileSystemInsets extends StatelessWidget {
  const MobileSystemInsets({super.key, required this.child, this.platform});
  final Widget child;

  /// Overrides [defaultTargetPlatform] (tests).
  final TargetPlatform? platform;

  static bool appliesTo(TargetPlatform platform) =>
      platform == TargetPlatform.android || platform == TargetPlatform.iOS;

  @override
  Widget build(BuildContext context) {
    if (!appliesTo(platform ?? defaultTargetPlatform)) return child;
    final theme = Theme.of(context);
    final dark = theme.brightness == Brightness.dark;
    return AnnotatedRegion<SystemUiOverlayStyle>(
      value: (dark ? SystemUiOverlayStyle.light : SystemUiOverlayStyle.dark)
          .copyWith(statusBarColor: Colors.transparent),
      child: ColoredBox(
        color: theme.colorScheme.surfaceContainerLow,
        // The bottom inset stays with the navigation bars and sheets, which
        // already handle it.
        child: SafeArea(bottom: false, child: child),
      ),
    );
  }
}
