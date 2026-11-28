//===========================================================================//
//
// Purpose: Immutable file bytes shared by producers, caches and open handles.
//
//===========================================================================//
#ifndef FILEBYTES_H
#define FILEBYTES_H

#include "tier0/platform.h"

#include <memory>
#include <vector>

typedef std::shared_ptr<const std::vector<uint8>> FileBytes_t;

#endif // FILEBYTES_H
