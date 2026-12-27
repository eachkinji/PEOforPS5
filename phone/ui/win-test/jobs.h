/* Windows desktop fixture only. The PEO apps never submit any SDK jobs.
 * Inject this include directory before sdk/runtime when the test compiler
 * has no pthread headers. Production builds always use FruitBasket jobs.h. */
#pragma once
#ifndef _WIN32
#error "Use FruitBasket's jobs.h on non-Windows platforms"
#endif
#define PHONE_JOB_PER_PASS 8
static void jobs_deliver(int count) { (void)count; }
static int jobs_settle(double timeout) { (void)timeout; return 0; }
static void lifecycle_stop(const char *why) { (void)why; }
