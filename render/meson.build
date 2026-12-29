egl_dep = dependency('egl')
gles_dep = dependency('glesv2')
gbm_dep = dependency('gbm')
vk_dep = dependency('vulkan', required: false)

subdir('shaders')

deps = [
    gbm_dep,
    shaders_dep,
    egl_dep,
    gles_dep,
]

render_sources = files(
  'gl/egl.c',
  'gl/gles.c',
  'b_allocator.c',
  'renderer.c',
)

conf = configuration_data()
conf.set('CHARM_HAVE_VULKAN', vk_dep.found())
configure_file(output: 'config.h', configuration: conf)

if vk_dep.found()
  render_sources += files('vk/vulkan.c')
  deps += vk_dep
endif

render_dep = declare_dependency(
  sources: render_sources,
  include_directories: include_directories('.'),
  dependencies: deps
)

