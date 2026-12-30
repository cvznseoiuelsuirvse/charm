libinput_dep = dependency('libinput')
libudev_dep = dependency('libudev')
libxkb_dep = dependency('xkbcommon')
libseat_dep = dependency('libseat', required: false)

lilac_daemon_sources = files(
 'impl/lilac/daemon.c',
 'impl/lilac/vt.c',
 'impl/lilac/sock.c',
)

lilac_impl_sources = files(
  'impl/lilac/seat.c',
  'impl/lilac/sock.c',
)

libseat_impl_sources = files(
  'impl/libseat.c', 
)

sources = files(
  'session.c',
  'input.c'
)
deps = [
  libxkb_dep,
  libinput_dep, 
  libudev_dep
]
include_lilac = get_option('include_lilac')

if not include_lilac and not libseat_dep.found()
  error('libseat was not found and include_lilac was set to false. at least 1 seat backend must be used (libseat is used by default). either include lilac or install libseat')
endif

if include_lilac
  sources += lilac_impl_sources
endif

if libseat_dep.found()
  sources += libseat_impl_sources
  deps += libseat_dep
endif

conf = configuration_data()
conf.set('CHARM_HAVE_LIBSEAT', libseat_dep.found())
conf.set('CHARM_HAVE_LILAC', include_lilac)
configure_file(output: 'config.h', configuration: conf)

seat_dep = declare_dependency(
  sources: sources,
  dependencies: deps,
)

executable('lilac', lilac_daemon_sources,
  dependencies: [
    util_dep,
  ],
  c_args: c_args,
  install: true,
)
