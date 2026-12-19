fonts_sources = files(
  'fontconfig.c',
  'fonts.c',
  'xml-parser.c',
)
fonts_include = include_directories('..')
fonts_dep = declare_dependency(
  include_directories: fonts_include,
  sources: fonts_sources,
)
