'use strict';

export async function init() {
    try {
        const comm = await import('./system/comm.js');
        comm.setup();
        return comm;
    } catch (err) {
        // default no-op functions
        return {
            setup : async function() {},
            setConnections : function(_) {},
            worldInit : async function(_) {},
            onFrame : async function() {},
            onExit: async function(_) {},
            pushCommandData: async function (_) {},
        };
    }
}
