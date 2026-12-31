#ifndef COCKATRICE_COPY_ORIGIN_PTR_H
#define COCKATRICE_COPY_ORIGIN_PTR_H

#include <memory>

/// The recorded copiable values of an object (copy_origin.h), for the headers that only carry them.
struct CopyOrigin;
using CopyOriginPtr = std::shared_ptr<const CopyOrigin>;

#endif
