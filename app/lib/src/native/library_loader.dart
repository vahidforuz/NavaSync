// Locates and opens libnavasync_c without developer-specific paths.

import 'dart:ffi';
import 'dart:io';

import 'package:path/path.dart' as p;

import 'bindings.dart';

/// Raised when the native engine cannot be loaded.
class NativeLibraryException implements Exception {
  NativeLibraryException(this.message, this.searched);
  final String message;
  final List<String> searched;
  @override
  String toString() => '$message\nSearched:\n  ${searched.join('\n  ')}';
}

String get nativeLibraryFileName {
  if (Platform.isAndroid) return 'libnavasync_c.so';
  if (Platform.isWindows) return 'navasync_c.dll';
  if (Platform.isMacOS) return 'libnavasync_c.dylib';
  return 'libnavasync_c.so';
}

/// Candidate locations, most specific first.
///
/// On Android the library (and its dependencies libverovio.so, libpdfium.so and
/// libc++_shared.so) is packaged in the APK's `lib/<abi>/` directory and is
/// opened by its bare name, which the system linker resolves in the
/// application's native library directory. Desktop paths are never searched.
///
/// On the desktop:
///  1. `NAVASYNC_LIBRARY` (explicit file path);
///  2. `lib/` next to the application executable (installed bundle);
///  3. the CMake build trees of this repository (`build/<preset>/bindings/c_api`),
///     found by walking up from the working directory (development, tests);
///  4. the bare file name (system loader paths, `LD_LIBRARY_PATH`).
List<String> nativeLibraryCandidates(
    {Map<String, String>? environment, String? executable, String? workingDir, bool? android}) {
  if (android ?? Platform.isAndroid) return const ['libnavasync_c.so'];
  final env = environment ?? Platform.environment;
  final out = <String>[];
  final explicit = env['NAVASYNC_LIBRARY'];
  if (explicit != null && explicit.isNotEmpty) out.add(explicit);
  final exeDir = p.dirname(executable ?? Platform.resolvedExecutable);
  out.add(p.join(exeDir, 'lib', nativeLibraryFileName));
  var dir = p.normalize(p.absolute(workingDir ?? Directory.current.path));
  for (var i = 0; i < 6; i++) {
    for (final preset in const ['default', 'debug', 'asan']) {
      out.add(p.join(dir, 'build', preset, 'bindings', 'c_api', nativeLibraryFileName));
    }
    final parent = p.dirname(dir);
    if (parent == dir) break;
    dir = parent;
  }
  out.add(nativeLibraryFileName);
  return out;
}

NavaSyncBindings? _cached;
String? _loadedFrom;

/// Path the library was loaded from (after [loadNavaSync]).
String? get loadedLibraryPath => _loadedFrom;

/// Opens the library once per isolate and checks its ABI version.
NavaSyncBindings loadNavaSync() {
  final cached = _cached;
  if (cached != null) return cached;
  final candidates = nativeLibraryCandidates();
  final errors = <String>[];
  for (final candidate in candidates) {
    final isBareName = !candidate.contains(Platform.pathSeparator);
    if (!isBareName && !File(candidate).existsSync()) continue;
    try {
      final lib = DynamicLibrary.open(candidate);
      final bindings = NavaSyncBindings(lib);
      final abi = bindings.abiVersion();
      if (abi != kExpectedAbiVersion) {
        errors.add('$candidate: ABI version $abi, expected $kExpectedAbiVersion');
        continue;
      }
      _cached = bindings;
      _loadedFrom = candidate;
      return bindings;
    } on ArgumentError catch (e) {
      errors.add('$candidate: ${e.message}');
    }
  }
  throw NativeLibraryException(
      'The MaestroVision engine library ($nativeLibraryFileName) could not be loaded.'
      '${errors.isEmpty ? '' : '\n${errors.join('\n')}'}',
      candidates);
}
