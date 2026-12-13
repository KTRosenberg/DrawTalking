//
//  TCP_Client.mm
//  Make The Thing
//
//  Created by Toby Rosenberg on 6/28/20.
//  Copyright © 2020 Toby Rosenberg. All rights reserved.
//

#import <Foundation/Foundation.h>
#import <netinet/tcp.h>
#import "TCP_Client.h"
#import "extension_server.h"
#import "Make_The_Thing-Swift.h"
#include "mtt_core_platform.h"

#include "misc_platform.hpp"

struct Message_Subscriber_Info {
    void (*handler)(void*, void*);
    void* ctx;
};

static inline MTT_Logger tcp_client_logger = {.logger = os_log_create("mtt.main", "net"), .buf = new mtt::String()};

@interface TCP_Client()
{
    NSTimer*  timer;
    BOOL first_launch;
    robin_hood::unordered_set<Data_Handler*> subscribers;
    robin_hood::unordered_map<mtt::String, std::vector<Message_Subscriber_Info>> message_subscribers;
    usize msg_id;
    uint64 self_id;
}
@end

@implementation TCP_Client

- (void)load:(NSString* _Nonnull) message {
    NSData* data_send = [[@"LOAD" stringByAppendingFormat:@"%@" TCP_CLIENT_MESSAGE_END_DELIMITER, message] dataUsingEncoding:NSUTF8StringEncoding];
    [self->async_socket writeData:data_send withTimeout:-1 tag:0];
}

- (void)query:(NSString* _Nonnull) message {
    
    NSData* data_send = [message dataUsingEncoding:NSUTF8StringEncoding];
    [self->async_socket writeData:data_send withTimeout:-1 tag:msg_id];
    msg_id += 1;
}

- (void)sendMessage:(NSString* _Nonnull) message {
    NSData* data_send = [message dataUsingEncoding:NSUTF8StringEncoding];
    [self->async_socket writeData:data_send withTimeout:-1 tag:msg_id];
    msg_id += 1;
}

- (void)socket:(GCDAsyncSocket *)sock didConnectToHost:(NSString *)host port:(UInt16)port {
    
    MTT_log_debugl(&tcp_client_logger, "socket:didConnectToHost:%{public}@ port:%hu", host, port);
    

    [sock performBlock:^{
#if MTT_PLATFORM != MTT_PLATFORM_TYPE_MACOS_DESKTOP
        if ([sock enableBackgroundingOnSocket]) {
            MTT_log_debugl(&tcp_client_logger, "%{public}s\n", "Enabled backgrounding on socket");
        } else {
            MTT_log_debugl(&tcp_client_logger, "%{public}s\n", "Enabling backgrounding failed!");
        }
#endif
        auto fd = [self->async_socket socket6FD];
        if (fd == -1) {
            fd = [self->async_socket socket4FD];
        }
        
        if (fd != -1) {
            auto no_delay = 1;
            if (setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &no_delay, sizeof(no_delay)) == -1) {
                MTT_log_debugl(&tcp_client_logger, "TCP_NODELAY couldn't be enabled %{public}s\n", strerror(errno));
            }
        }

    }];
    
    self->host = host;
    self->port = port;
    self->is_disconnected = false;
    
    if (!self->first_launch) {
        for (auto i = subscribers.begin(); i != subscribers.end(); ++i) {
            Data_Handler* handler = (*i);

            handler->on_reset((void*)handler);
        }
        
        auto& subs = message_subscribers["reconnect"];
        for (auto i = subs.begin(); i != subs.end(); ++i) {
            Message_Subscriber_Info* info = &(*i);
            
            (info->handler)(info->ctx, nullptr);
        }
    } else {
        self->first_launch = NO;
        
        auto& subs = message_subscribers["connect-first-time"];
        for (auto i = subs.begin(); i != subs.end(); ++i) {
            Message_Subscriber_Info* info = &(*i);
            
            (info->handler)(info->ctx, nullptr);
        }
    }
    
//    NSData* data = [@"Hello from the client!\n" dataUsingEncoding:NSUTF8StringEncoding];
    [sock readDataToData:[GCDAsyncSocket CRLFData] withTimeout:-1 tag:1];
}

- (void)socket:(GCDAsyncSocket *)sock didReceiveTrust:(SecTrustRef)trust
    completionHandler:(void (^)(BOOL shouldTrustPeer))completionHandler {
    
    MTT_log_debugl(&tcp_client_logger, "%{public}s\n", "socket:shouldTrustPeer:");
}

- (void)socketDidSecure:(GCDAsyncSocket *)sock {
    MTT_log_debugl(&tcp_client_logger, "%{public}s\n", "socketDidSecure:");
}

- (void)socket:(GCDAsyncSocket *)sock didWriteDataWithTag:(long)tag {
    //NSLog(@"socket:didWriteDataWithTag:");
    [sock readDataToData:[GCDAsyncSocket CRLFData] withTimeout:-1 tag:1];
}

- (void)socket:(GCDAsyncSocket *)sock didReadData:(NSData *)data withTag:(long)tag {
    @autoreleasepool {
        static constexpr const int CMD_LENGTH = 4;
        
        //NSLog(@"socket:didReadData:withTag: command: %@\n", cmd);
        static NSData* data_send = [@"PING" TCP_CLIENT_MESSAGE_END_DELIMITER dataUsingEncoding:NSUTF8StringEncoding];
        [sock writeData:data_send withTimeout:-1 tag:0];
        
        #define STR_4_BYTES_TO_INT_32_(s) \
            ((uint32) s[0]) | \
            (((uint32) s[1]) << 8) | \
            (((uint32) s[2]) << 16) | \
            (((uint32) s[3]) << 24)
        
        enum MSG_RECV_TYPE : uint32 {
            MSG_RECV_TYPE_UNKNOWN = 0,
            MSG_RECV_TYPE_PONG = STR_4_BYTES_TO_INT_32_("PONG"),
            // nlf:
            MSG_RECV_TYPE_nlf = STR_4_BYTES_TO_INT_32_("nlf:"),
            // nlh:
            MSG_RECV_TYPE_nlh = STR_4_BYTES_TO_INT_32_("nlh:"),
            // syn:
            MSG_RECV_TYPE_syn = STR_4_BYTES_TO_INT_32_("syn:"),
            // ldf:
            MSG_RECV_TYPE_ldf = STR_4_BYTES_TO_INT_32_("ldf:"),
            // dyl:
            MSG_RECV_TYPE_dyl = STR_4_BYTES_TO_INT_32_("dyl:"),
            // EXFR
            MSG_RECV_TYPE_EXFR = STR_4_BYTES_TO_INT_32_("EXFR"),
            // exU:
            MSG_RECV_TYPE_exU = STR_4_BYTES_TO_INT_32_("exU:"),
        };
        
        #undef STR_4_BYTES_TO_INT_32_
        
        // convert 4-byte string to 4-byte int enum for switch-case look-up
        MSG_RECV_TYPE cmd = MSG_RECV_TYPE_UNKNOWN;
        memcpy(&cmd, data.bytes, CMD_LENGTH);
        
        switch (cmd) {
        case MSG_RECV_TYPE_nlf: {
        
            //MTT_print("%s\n", "received nlp command");
            
            NSString* from_data = [[NSString alloc] initWithBytes:data.bytes length:data.length encoding:NSUTF8StringEncoding];
            
            
            NSRange ID_range = [from_data rangeOfString:@"&"];
            //            if (ID_range.location == NSNotFound) {
            //                NSLog(@"string was not found\n");
            //            } else {
            //                NSLog(@"position %lu length %lu\n", (unsigned long)ID_range.location, (unsigned long)ID_range.length);
            //            }
            
            NSRange modification_count_range = [from_data rangeOfString:@"|"];
            //            if (modification_count_range.location == NSNotFound) {
            //                NSLog(@"string was not found\n");
            //            } else {
            //                NSLog(@"position %lu length %lu\n", (unsigned long)modification_count_range.location, (unsigned long)modification_count_range.length);
            //            }
            
            usize ID                 = [[from_data substringWithRange:NSMakeRange(CMD_LENGTH, ID_range.location - 1)] intValue];
            usize modification_count = [[from_data substringWithRange:NSMakeRange(ID_range.location + 1, modification_count_range.location - ID_range.location - 1)] intValue];
            NSString* msg = [from_data substringWithRange:NSMakeRange(modification_count_range.location + 1, from_data.length - modification_count_range.location - 1)];
            
            NSData* final_data = [msg dataUsingEncoding:NSUTF8StringEncoding];
            
            
            //            NSLog(@"{\n\t[%@][%@] [%llu] [%llu]\n}\n", from_data, msg, ID, modification_count);
            //            return;
            
            for (auto i = subscribers.begin(); i != subscribers.end(); ++i) {
                Data_Handler* handler = (*i);
                
                handler->handler((void*)handler, (__bridge void*)final_data, final_data.length, mtt_time_seconds(), ID, modification_count, 1, {});
            }
            break;
        }
        case MSG_RECV_TYPE_nlh: {
            //MTT_print("%s\n", "received nlp command");
            
            NSString* from_data = [[NSString alloc] initWithBytes:data.bytes length:data.length encoding:NSUTF8StringEncoding];
            
            
            NSRange ID_range = [from_data rangeOfString:@"&"];
            //            if (ID_range.location == NSNotFound) {
            //                NSLog(@"string was not found\n");
            //            } else {
            //                NSLog(@"position %lu length %lu\n", (unsigned long)ID_range.location, (unsigned long)ID_range.length);
            //            }
            
            NSRange modification_count_range = [from_data rangeOfString:@"|"];
            //            if (modification_count_range.location == NSNotFound) {
            //                NSLog(@"string was not found\n");
            //            } else {
            //                NSLog(@"position %lu length %lu\n", (unsigned long)modification_count_range.location, (unsigned long)modification_count_range.length);
            //            }
            
            usize ID                 = [[from_data substringWithRange:NSMakeRange(CMD_LENGTH, ID_range.location - 1)] intValue];
            usize modification_count = [[from_data substringWithRange:NSMakeRange(ID_range.location + 1, modification_count_range.location - ID_range.location - 1)] intValue];
            NSString* msg = [from_data substringWithRange:NSMakeRange(modification_count_range.location + 1, from_data.length - modification_count_range.location - 1)];
            
            NSData* final_data = [msg dataUsingEncoding:NSUTF8StringEncoding];
            
            
            //            NSLog(@"{\n\t[%@][%@] [%llu] [%llu]\n}\n", from_data, msg, ID, modification_count);
            //            return;
            
            
            for (auto i = subscribers.begin(); i != subscribers.end(); ++i) {
                Data_Handler* handler = (*i);
                
                handler->handler((void*)handler, (__bridge void*)final_data, final_data.length, mtt_time_seconds(), ID, modification_count, 0, {});
            }
            break;
        }
        case MSG_RECV_TYPE_syn: {
            NSString* from_data = [[NSString alloc] initWithBytes:data.bytes length:data.length encoding:NSUTF8StringEncoding];
            
            
            NSRange ID_range = [from_data rangeOfString:@"&"];
            if (ID_range.location == NSNotFound) {
                MTT_log_debugl(&tcp_client_logger, "%{public}s\n", "string was not found\n");
            } else {
                MTT_log_debugl(&tcp_client_logger, "position %lu length %lu\n", (unsigned long)ID_range.location, (unsigned long)ID_range.length);
            }
            
            NSRange modification_count_range = [from_data rangeOfString:@"|"];
            //            if (modification_count_range.location == NSNotFound) {
            //                NSLog(@"string was not found\n");
            //            } else {
            //                NSLog(@"position %lu length %lu\n", (unsigned long)modification_count_range.location, (unsigned long)modification_count_range.length);
            //            }
            
            usize ID                 = [[from_data substringWithRange:NSMakeRange(CMD_LENGTH, ID_range.location - 1)] intValue];
            //        usize
            [[from_data substringWithRange:NSMakeRange(ID_range.location + 1, modification_count_range.location - ID_range.location - 1)] intValue];
            NSString* msg = [from_data substringWithRange:NSMakeRange(modification_count_range.location + 1, from_data.length - modification_count_range.location - 1)];
            
            if (self->on_query_result != nil) {
                self->on_query_result(self, (__bridge void*)msg, ID);
            }
            break;
        }
        case MSG_RECV_TYPE_ldf: {
            NSString* from_data = [[NSString alloc] initWithBytes:data.bytes length:data.length encoding:NSUTF8StringEncoding];
            
            NSRange path_range = [from_data rangeOfString:@"|"];
            NSString* path = [from_data substringWithRange:NSMakeRange(CMD_LENGTH, path_range.location - CMD_LENGTH)];
            NSString* msg = [from_data substringFromIndex:path_range.location + 1];
            //
            //        NSString* msg = [from_data substringWithRange:NSMakeRange(modification_count_range.location + 1, from_data.length - modification_count_range.location - 1)];
            
            //        NSString* msg = [from_data substringWithRange:NSMakeRange(path_range.location + 1, [from_data length] - path_range.location - 3)];
            
            // NSLog(@"Received path=%@ msg=%@", path, msg);
            
            if (on_load != nil) {
                self->on_load(self, (__bridge void*)path, (__bridge void*)msg);
            }
            break;
        }
        case MSG_RECV_TYPE_dyl: {
            NSString* from_data = [[NSString alloc] initWithBytes:data.bytes length:data.length encoding:NSUTF8StringEncoding];
            NSString* msg = [from_data substringFromIndex:CMD_LENGTH];
            mtt::String msg_str = mtt::String([msg cStringUsingEncoding:NSUTF8StringEncoding]);
            msg_str = msg_str.substr(0, msg_str.size() - 2);
            auto& subs = message_subscribers["dyl"];
            for (auto i = subs.begin(); i != subs.end(); ++i) {
                Message_Subscriber_Info* info = &(*i);
                
                (info->handler)(info->ctx, (void*)&msg_str);
            }
            break;
        }
        case MSG_RECV_TYPE_EXFR: {
            NSString* from_data = [[NSString alloc] initWithBytes:data.bytes length:data.length encoding:NSUTF8StringEncoding];
            //NSLog(@"EXFR: %@\n", from_data);
            NSString* msg = [from_data substringFromIndex:CMD_LENGTH];
            mtt::String msg_str = mtt::String([msg cStringUsingEncoding:NSUTF8StringEncoding]);
            
            self->on_message((void*)&msg_str, msg_str.size(), (void*)self->on_message_ctx);
            break;
        }
        case MSG_RECV_TYPE_exU: {
            NSString* from_data = [[NSString alloc] initWithBytes:data.bytes length:data.length encoding:NSUTF8StringEncoding];
            //NSLog(@"EXFR: %@\n", from_data);
            NSString* msg = [from_data substringFromIndex:CMD_LENGTH];
            mtt::String msg_str = mtt::String([msg cStringUsingEncoding:NSUTF8StringEncoding]);
            
            msg_str = msg_str.substr(0, msg_str.size() - 2);

            auto& subs = self->message_subscribers["exU:"];
            for (auto i = subs.begin(); i != subs.end(); ++i) {
                Message_Subscriber_Info* info = &(*i);
                
                (info->handler)(info->ctx, (void*)&msg_str);
            }
            break;
        }
        case MSG_RECV_TYPE_PONG: {
            break;
        }
        case MSG_RECV_TYPE_UNKNOWN: {
            break;
        }
        }
    }
}

- (void)socket:(GCDAsyncSocket *)sock didReadPartialDataOfLength:(NSUInteger)partialLength tag:(long)tag {
//    NSLog(@"READ\n");
////    [async_socket readDataToLength:partialLength withTimeout:-1 tag:0];
//    NSData* data = [@"Hello from the client!\n" dataUsingEncoding:NSUTF8StringEncoding];
//    [sock writeData:data withTimeout:-1 tag:0];
    
    //NSLog(@"Read partial data...\n");

}

-(void)connect {
    NSError *error = nil;
    
    //NSLog(@"Trying to connect to host=[%@]\n", self->host);
    [async_socket connectToHost:self->host onPort:self->port error:&error];
    if (error != nil) {
        MTT_log_debugl(&tcp_client_logger, "connectToHost Error: \"%{public}@\"", error);
        if ([self->timer isValid]) {
            [self->timer invalidate];
        }
        self->timer = nil;
        
        [self socketDidDisconnect:self->async_socket withError:error];
    } else {
        if ([self->timer isValid]) {
            [self->timer invalidate];
        }
        self->timer = nil;
    }
}

-(void)reconnect:(NSTimer *)timer {
    NSError *error = nil;
    //static bool reconnectAttempted = false;
    //NSLog(@"Trying to connect to host=[%@]\n", self->host);
    [async_socket connectToHost:self->host onPort:self->port error:&error];
    if (error != nil) {
        MTT_log_debugl(&tcp_client_logger, "connectToHost Error: \"%{public}@\"", error);
        if ([self->timer isValid]) {
            [self->timer invalidate];
        }
        self->timer = nil;
        
        [self socketDidDisconnect:self->async_socket withError:error];
    } else {
        if ([self->timer isValid]) {
            [self->timer invalidate];
        }
        self->timer = nil;
    }
}

- (void)socketDidDisconnect:(GCDAsyncSocket *)sock withError:(NSError *_Nullable)err {
    if (err != nil) {
        MTT_log_debugl(&tcp_client_logger, "socketDidDisconnect:withError: \"%{public}@\"", err);
    }
    
    self->is_disconnected = true;
    
    if (!self->timer) {
        self->timer = [NSTimer scheduledTimerWithTimeInterval:4.0f
                                                       target:self
                                                     selector:@selector(reconnect:)
                                                     userInfo:nil
                                                      repeats:YES];
    }
}

- (void)write:(NSData*)data withTag:(long)tag {
    //NSLog(@"writing!!!!!!!!!!!\n");
    [async_socket writeData:data withTimeout:-1 tag:tag];
}

- (void)subscribe:(Data_Handler*)handler {
    subscribers.insert(handler);
    MTT_print("%s\n", "Subscribed to net client");
}
- (void)subscribe_message:(const mtt::String&) message_name withHandler:(void (*)(void*, void*))handler andContext:(void*)ctx {
    message_subscribers[message_name].push_back({handler, ctx});
}

- (void)set_message_handler:(void(*)(void*, usize, void*)) handler withContext:(void*)ctx {
    self->on_message = handler;
    self->on_message_ctx = ctx;
}

-(nonnull instancetype)initWithHost:(NSString*)host port:(UInt16)port selfID:(uint64)self_id {
    self = [super init];
    if (self) {
        MTT_print("%s\n", "initializing net client");
        
        self->host = host;
        self->port = port;
        self->first_launch = YES;
        self->is_disconnected = true;
        self->on_load = nil;
        self->user_data = NULL;
        self->msg_id = 0;
        self->self_id = self_id;
        self->on_message = [](void*, usize, void*) {};
        self->on_message_ctx = nullptr;
    }

    return self;
}


@end

void subscribe_message_platform(int channel, const mtt::String& message_name, void (*handler)(void*, void*), void* ctx)
{
    MTT_Core* core = (MTT_Core*)ctx;
    MTT_Core_Platform* core_platform = (MTT_Core_Platform*)core->core_platform;
    
    switch (channel) {
    case DRAWTALK_SERVER_PARALLEL_COMMAND_INDEX_DEFAULT: {
        TCP_Client* client = core_platform->net_client;
        [client subscribe_message:message_name withHandler:handler andContext:ctx];
        break;
    }
    case DRAWTALK_SERVER_PARALLEL_COMMAND_INDEX_QUICK_COMMAND: {
        TCP_Client* client = core_platform->net_client_msgs;
        [client subscribe_message:message_name withHandler:handler andContext:ctx];
        break;
    }
    }
}

void set_net_message_handler(void (*handler)(void*, usize, void*), void* ctx)
{
    MTT_Core* core = (MTT_Core*)ctx;
    MTT_Core_Platform* core_platform = (MTT_Core_Platform*)core->core_platform;
    TCP_Client* client = core_platform->net_client_msgs;
    [client set_message_handler:handler withContext:ctx];
}

void net_write(void* bytes, usize length) 
{
    NSMutableData* data = [NSMutableData dataWithBytes:bytes length:(NSUInteger)length];
    static constexpr const uint8 END_DELIMITER = TCP_CLIENT_MESSAGE_END_DELIMITER_AS_BYTE;
    [data appendBytes:&END_DELIMITER length:1];
    
    MTT_Core* core = mtt_core_ctx();
    MTT_Core_Platform* core_platform = (MTT_Core_Platform*)core->core_platform;
    TCP_Client* client = core_platform->net_client_msgs;
    
    [client write:data withTag:-1];
}

void net_clients_connect(void)
{
    MTT_Core* core = mtt_core_ctx();
    MTT_Core_Platform* core_platform = (MTT_Core_Platform*)core->core_platform;
    
    [core_platform->net_client connect];
    [core_platform->net_client_msgs connect];
}

