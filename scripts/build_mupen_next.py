"""Reproducible Next build adaptations, leaving the pinned checkout untouched."""
from pathlib import Path
import re
import shutil


def replace_checked(text, old, new):
    if old not in text:
        raise RuntimeError(f'Review Next integration: missing {old!r}')
    return text.replace(old, new)


def prepare_recipe(source, build):
    build.mkdir(parents=True, exist_ok=True)
    original = source / 'GLideN64/src/GLideNHQ'
    filters = build / 'GLideNHQ'
    shutil.copytree(original, filters, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns('*.o', 'TextureFilters_xbrz.*'))
    header = filters / 'TextureFilters.h'
    header.write_text(replace_checked(header.read_text(), '#include "TextureFilters_xbrz.h"', ''))
    for filename, expected in (('TextureFilters.cpp', 5), ('TxFilter.cpp', 4)):
        file = filters / filename
        contents, count = re.subn(
            r'^[ \t]*case BRZ[2-6]X_ENHANCEMENT:.*?(?=^[ \t]*(?:case |default:))', '',
            file.read_text(), flags=re.MULTILINE | re.DOTALL)
        if count != expected or 'xbrz::' in contents:
            raise RuntimeError(f'Review xBRZ exclusion in {filename}')
        file.write_text(contents)

    frontend = build / 'libretro'
    frontend.mkdir(exist_ok=True)
    bridge = (source / 'libretro/libretro.c').read_text()
    bridge = replace_checked(bridge, '    init_audio_libretro(audio_buffer_size);',
        '''    if (!game_thread)
    {
        initializing = true;
        retro_thread = co_active();
        game_thread = co_create(65536 * sizeof(void*) * 16, (void (*)(void))EmuThreadFunction);
    }

    init_audio_libretro(audio_buffer_size);''')
    bridge = replace_checked(bridge, 'void retro_unload_game(void)\n{',
        '''void retro_unload_game(void)
{
    /* Finish the non-threaded coroutine while the frontend GPU context exists. */
    if (load_game_successful && !EnableThreadedRenderer)
    {
        if (!initializing)
        {
            CoreDoCommand(M64CMD_STOP, 0, NULL);
            co_switch(game_thread);
        }
        CoreDoCommand(M64CMD_ROM_CLOSE, 0, NULL);
        co_delete(game_thread);
        game_thread = NULL;
        load_game_successful = false;
    }
''')
    # Loading, gameplay and save operations can run on different host threads.
    # Always yield to the caller of this operation, not the loading thread's stack.
    bridge = bridge.replace('co_switch(game_thread);',
                            'retro_thread = co_active(); co_switch(game_thread);')
    (frontend / 'libretro.c').write_text(bridge)

    # The pinned ARM64 libco backend omits the ABI-preserved floating-point
    # registers. A core yield can therefore corrupt the host's target FPS and
    # bypass its limiter, or corrupt floating-point state inside the core.
    libco = build / 'libco'
    shutil.copytree(source / 'libretro-common/libco', libco, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns('*.o'))
    arm = libco / 'aarch64.c'
    contents = arm.read_text()
    contents = replace_checked(contents,
        '      "  stp x16, x30, [x1, #160]\\n"',
        '      "  stp x16, x30, [x1, #160]\\n"\n' + '\n'.join(
            f'      "  stp d{i}, d{i+1}, [x1, #{176 + (i-8)*8}]\\n"'
            for i in range(8, 16, 2)))
    contents = replace_checked(contents,
        '      "  ldp x16, x17, [x0, #160]\\n"',
        '\n'.join(f'      "  ldp d{i}, d{i+1}, [x0, #{176 + (i-8)*8}]\\n"'
                  for i in range(8, 16, 2)) + '\n' +
        '      "  ldp x16, x17, [x0, #160]\\n"')
    contents = replace_checked(contents, '   ptr     = (uint64_t*)handle;',
                               '   memset(handle, 0, 512);\n   ptr     = (uint64_t*)handle;')
    arm.write_text(contents)
    arm32 = libco / 'armeabi.c'
    arm32.write_text(replace_checked(arm32.read_text(),
        '   co_switch_arm(co_active_handle = handle, co_previous_handle);',
        '''   co_switch_arm(co_active_handle = handle, co_previous_handle);
   /* Spill ABI-preserved VFP registers onto each coroutine's own stack. */
   __asm__ volatile("" ::: "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15");'''))
    options, count = re.subn(r'^.*\{"[2-6]xBRZ", NULL\},\n', '',
                            (source / 'libretro/libretro_core_options.h').read_text(), flags=re.MULTILINE)
    if count != 5:
        raise RuntimeError('Review excluded Next texture-filter options')
    start = options.index('CORE_NAME "-ThreadedRenderer"')
    end = options.index('CORE_NAME ', start + len('CORE_NAME '))
    options = options[:start] + replace_checked(options[start:end], '{"True", "Enabled"},', '') + options[end:]
    (frontend / 'libretro_core_options.h').write_text(options)

    drawer_source = source / 'GLideN64/src/Graphics/OpenGLContext/opengl_BufferedDrawer.cpp'
    drawer = build / 'opengl_BufferedDrawer.cpp'
    # On drivers without coverage support, an enabled unbound attribute makes
    # every rectangle draw fail with GL_INVALID_OPERATION (including macOS).
    drawer.write_text(replace_checked(drawer_source.read_text(),
        'enableVertexAttribArray(rectAttrib::barycoords, true)',
        'enableVertexAttribArray(rectAttrib::barycoords, _glinfo.coverage)'))

    gl_info_source = drawer_source.with_name('opengl_GLInfo.cpp')
    gl_info = build / gl_info_source.name
    # Only the Android reader initializes EGL-image framebuffer textures.
    # Advertising it in the generic EGL/PBO build leaves the texture unallocated.
    gl_info.write_text(replace_checked(gl_info_source.read_text(),
        '\teglImage = (Utils::isEGLExtensionSupported("EGL_KHR_image_base") || Utils::isEGLExtensionSupported("EGL_KHR_image"));',
        '''#if defined(EGL) && defined(OS_ANDROID)
\teglImage = (Utils::isEGLExtensionSupported("EGL_KHR_image_base") || Utils::isEGLExtensionSupported("EGL_KHR_image"));
#else
\teglImage = false;
#endif'''))

    common = replace_checked((source / 'Makefile.common').read_text(),
                             '$(VIDEODIR_GLIDEN64)/src/GLideNHQ/TextureFilters_xbrz.cpp', '')
    common = common.replace('$(VIDEODIR_GLIDEN64)/src/GLideNHQ/', str(filters) + '/')
    common = replace_checked(common, '$(LIBRETRO_DIR)/libretro.c', str(frontend / 'libretro.c'))
    common = replace_checked(common, '$(LIBRETRO_COMM_DIR)/libco/libco.c', str(libco / 'libco.c'))
    common = replace_checked(common, 'CFLAGS += $(shell pkg-config --cflags zlib)', '')
    common = replace_checked(common, 'LDFLAGS += $(shell pkg-config --libs zlib)', 'LDFLAGS += -lz')
    common = replace_checked(common, '$(VIDEODIR_GLIDEN64)/src/Graphics/OpenGLContext/opengl_BufferedDrawer.cpp',
                             str(drawer))
    common = replace_checked(common, '$(VIDEODIR_GLIDEN64)/src/Graphics/OpenGLContext/opengl_GLInfo.cpp',
                             str(gl_info))
    common += f'\nINCFLAGS += -I{original} -I{drawer_source.parent}\n'
    (build / 'Makefile.common').write_text(common)
    recipe = replace_checked((source / 'Makefile').read_text(),
                             'include Makefile.common', f'include {build / "Makefile.common"}')
    recipe += '\nCPPFLAGS += -include math.h\n'
    path = build / 'Makefile'
    path.write_text(recipe)
    return path
