# vd-manifest: reads and checks vibeos-app.yaml (docs/developer/manifest.md). Shared by vibeos-devd and vibe-sdk, and
# by whatever else needs to know whether a project's manifest is right.
manifest_lib = static_library('vd-manifest', 'vd-manifest.c', dependencies: [glib, yaml])
manifest_dep = declare_dependency(link_with: manifest_lib, include_directories: include_directories('.'),
                                  dependencies: [glib, yaml])

test('manifest', executable('test-manifest', 'tests/test-manifest.c', dependencies: manifest_dep))
