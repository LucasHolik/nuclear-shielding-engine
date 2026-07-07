# Vendored GLAD loader (do not edit by hand)

Pre-generated OpenGL function loader for **OpenGL 3.3 core** plus the
`GL_KHR_debug` extension (used to surface GL errors under a debug context).

Vendored rather than FetchContent'd because glad2's CMake integration
generates the loader at configure time and needs Python — a dev-only
dependency the C++ build must not acquire.

This loader is used by **our** renderer (`app/src/render/`,
`app/src/platform/`) only. Dear ImGui's OpenGL3 backend uses its own
embedded loader; the two never mix.

## Regenerating

```sh
pip install glad2
glad --api='gl:core=3.3' --extensions='GL_KHR_debug' --out-path=. c
```

or use the web generator: https://gen.glad.sh/ (Generator: C/C++, API:
gl 3.3 core, Extensions: GL_KHR_debug).

Generated with glad2 from https://github.com/Dav1dde/glad.
Licence: generated code is public domain / WTFPL-or-CC0 + Apache-2.0
(see headers in the generated files).
