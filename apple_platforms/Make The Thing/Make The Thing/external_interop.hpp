//
//  external_interop.hpp
//  Make The Thing
//
//  Created by Toby Rosenberg on 9/20/26.
//  Copyright © 2026 Toby Rosenberg. All rights reserved.
//
#ifndef EXTERNAL_INTEROP_HPP
#define EXTERNAL_INTEROP_HPP

namespace mtt {

void External_World_setup(MTT_Core* core);
void External_World_simulation_update(MTT_Core* core);
void External_World_update(MTT_Core* core);
void External_World_on_exit(MTT_Core* core);

}

#endif


