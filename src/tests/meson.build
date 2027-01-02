test_array = executable('test_array', 'test_array.c', dependencies : libfsearch_core_dep)
test_query = executable('test_query', 'test_query.c', dependencies : libfsearch_core_dep)
test_query_highlights = executable('test_query_highlights', 'test_query_highlights.c', dependencies : libfsearch_core_dep)
test_size_utils = executable('test_size_utils', 'test_size_utils.c', dependencies : libfsearch_core_dep)
test_string_utils = executable('test_string_utils', 'test_string_utils.c', dependencies : libfsearch_core_dep)
test_time_utils = executable('test_time_utils', 'test_time_utils.c', dependencies : libfsearch_core_dep)
test_database_entry = executable('test_database_entry', 'test_database_entry.c', dependencies : libfsearch_core_dep)
test_database_include = executable('test_database_include', 'test_database_include.c', dependencies : libfsearch_core_dep)
test_database_exclude = executable('test_database_exclude', 'test_database_exclude.c', dependencies : libfsearch_core_dep)
test_database_chunked_array = executable('test_database_chunked_array', 'test_database_chunked_array.c', dependencies : libfsearch_core_dep)
test_database_index_store = executable('test_database_index_store', 'test_database_index_store.c', dependencies : libfsearch_core_dep)
test_column = executable('test_column', 'test_column.c', dependencies : libfsearch_core_dep)
test_config = executable('test_config', 'test_config.c', dependencies : libfsearch_core_dep)
test_database = executable('test_database', 'test_database.c', dependencies : libfsearch_core_dep)
test_database_file = executable('test_database_file', 'test_database_file.c', dependencies : libfsearch_core_dep)
test_file_system = executable('test_file_system', 'test_file_system.c', dependencies : libfsearch_core_dep)
test_advanced_search = executable('test_advanced_search', 'test_advanced_search.c', dependencies : libfsearch_core_dep)
test_bookmarks = executable('test_bookmarks', 'test_bookmarks.c', dependencies : libfsearch_core_dep)
test_history = executable('test_history', 'test_history.c', dependencies : libfsearch_core_dep)
test_content = executable('test_content', 'test_content.c', dependencies : libfsearch_core_dep)
test_media = executable('test_media', 'test_media.c', dependencies : libfsearch_core_dep, include_directories : fsearch_include_dirs)
test_instance = executable('test_instance', 'test_instance.c', dependencies : libfsearch_core_dep, include_directories : fsearch_include_dirs)
test_file_list = executable('test_file_list', 'test_file_list.c', dependencies : libfsearch_core_dep)
test_grid = executable('test_grid', 'test_grid.c', dependencies : libfsearch_dep)
test_image = executable('test_image', 'test_image.c', dependencies : libfsearch_dep)
test_shortcuts = executable('test_shortcuts', 'test_shortcuts.c', dependencies : libfsearch_core_dep)
test_rescan = executable('test_rescan', 'test_rescan.c', dependencies : libfsearch_core_dep)
test_rename = executable('test_rename', 'test_rename.c', dependencies : libfsearch_core_dep)
test_robustness = executable('test_robustness', 'test_robustness.c', dependencies : libfsearch_dep)
test_ui = executable('test_ui', ['test_ui.c', 'test_ui_utils.c'], dependencies : libfsearch_dep)
# Not a test, see the comment at its top
executable('benchmark_database', 'benchmark_database.c', dependencies : libfsearch_core_dep, build_by_default : false)

test('test_file_system',
     test_file_system,
     env : [
         'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
         'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
     timeout : 120,
)
test('test_column', test_column)
test('test_config', test_config)
test('test_advanced_search', test_advanced_search)
test('test_bookmarks', test_bookmarks)
test('test_history', test_history)
test('test_content', test_content)
test('test_media', test_media)
test('test_image', test_image)
test('test_grid', test_grid)
test('test_instance', test_instance)
test('test_file_list', test_file_list)
test('test_shortcuts', test_shortcuts)
test('test_rename', test_rename)
test('test_rescan', test_rescan, timeout : 240)
test('test_robustness', test_robustness, timeout : 300)
test('test_database',
     test_database,
     env : [
         'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
         'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
     timeout : 60,
)
test('test_database_file',
     test_database_file,
     env : [
         'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
         'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)
test('test_database_chunked_array',
     test_database_chunked_array,
     env : [
         'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
         'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)
test('test_database_index_store',
     test_database_index_store,
     env : [
         'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
         'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)
test('test_database_include',
     test_database_include,
     env : [
         'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
         'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)
test('test_database_exclude',
     test_database_exclude,
     env : [
         'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
         'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)
test('test_database_entry',
     test_database_entry,
     env : [
         'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
         'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)
test('test_array',
     test_array,
     env: [
       'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
       'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)
test('test_query',
     test_query,
     env: [
       'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
       'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)
test('test_query_highlights',
     test_query_highlights,
     env: [
       'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
       'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)
test('test_size_utils',
     test_size_utils,
     env: [
       'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
       'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)
test('test_string_utils',
     test_string_utils,
     env: [
       'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
       'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)
test('test_time_utils',
     test_time_utils,
     env: [
       'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
       'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
     ],
)

# Starts the app on a virtual display
xvfb_run = find_program('xvfb-run', required : false)
dbus_run_session = find_program('dbus-run-session', required : false)
xdotool = find_program('xdotool', required : false)
if xvfb_run.found() and dbus_run_session.found()
  # In parts, which run at the same time
  foreach part : ['search', 'open', 'files', 'dialogs', 'options', 'view', 'menus']
    test('test_ui_' + part,
         find_program('test_ui.sh'),
         args : [lsearch, test_ui, '/' + part + '/'],
         timeout : 180,
    )
  endforeach
  test('test_search_syntax',
       find_program('test_search_syntax.sh'),
       args : [lsearch_cli, lsearch],
       timeout : 120,
  )
  test('test_cli',
       find_program('test_cli.sh'),
       args : [lsearch_cli, lsearch],
  )
endif
if xvfb_run.found() and dbus_run_session.found() and xdotool.found()
  test('test_app_start',
       find_program('test_app_start.sh'),
       args : [lsearch],
       timeout : 90,
  )
endif
