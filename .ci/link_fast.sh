#!/bin/sh
# CMAKE_CXX_LINKER_LAUNCHER of the server tests: links with mold, which is many times faster, and falls back to the
# compiler's own linker when mold is missing or cannot link the program. mold is stricter in places: it wants `rng`
# defined even in a test that never reaches it. A real link error is thus reported by the usual linker.
case " $* " in
  # The server itself: the usual linker also notices a library that is missing from target_link_libraries or comes in
  # the wrong order, which mold forgives. These two link nearly every library.
  *" -o servatrice/"*) exec "$@" ;;
esac
"$@" -fuse-ld=mold 2>/dev/null && exit 0
echo "mold could not link this one, using the default linker"
exec "$@"
