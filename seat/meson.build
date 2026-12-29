subdir('session')

libinput_dep = dependency('libinput')
libudev_dep = dependency('libudev')
libxkb_dep = dependency('xkbcommon')

seat_sources = files(
  'input.c',
)

seat_dep = declare_dependency(
  sources: seat_sources,
  dependencies: [
    session_dep,
    libxkb_dep,
    libinput_dep, 
    libudev_dep
  ],
)
