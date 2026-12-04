"""Remove build-machine search paths and overrides from a dedicated test app only."""
import ntpath


def isolated_environment(environment, system32, ffmpeg):
    if not ntpath.isabs(system32) or ntpath.basename(ntpath.normpath(system32)).lower() != 'system32':
        raise RuntimeError('Invalid OS directory for isolated app environment')
    if not ntpath.isabs(ffmpeg) or ntpath.splitext(ffmpeg)[1].lower() != '.exe':
        raise RuntimeError('Explicit MP3 encoder is required for isolated app qualification')
    blocked = {'GTB_ENGINE', 'GTB_CLI', 'GTB_SOUNDBANK', 'GTB_FFMPEG', 'GTB_RENDER_LIFETIME',
               'QT_PLUGIN_PATH', 'QT_QPA_PLATFORM_PLUGIN_PATH', 'QML_IMPORT_PATH', 'QML2_IMPORT_PATH', 'PATH'}
    result = {key: value for key, value in environment.items() if key.upper() not in blocked}
    result['PATH'] = system32 + ';' + ntpath.join(system32, 'WindowsPowerShell', 'v1.0')
    result['GTB_FFMPEG'] = ffmpeg
    return result
