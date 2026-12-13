#ifndef dynamic_versioning_hpp
#define dynamic_versioning_hpp

#if __has_include ("version.hpp")
#include "version.hpp"
#else

#ifndef version_hpp
#define version_hpp
#define VERSION_NUMBER 0
#define VERSION(f_name) f_name ## _ ## 0
#endif

#endif

#endif /* dynamic_versioning_hpp */

