"""Reproduce WFC restarting a parked TCP/IP worker in the same guest slot."""
from pathlib import Path
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[1] / "port/platform/os.c").read_text()


def section(start, end):
    offset = source.index(start)
    return source[offset:source.index(end, offset)]


program = """
#include <assert.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stdlib.h>
#define PORT_SWITCH
typedef int OSIntrMode;
typedef struct { int mState; } OSThread;
enum { THREAD_STATE_FINISHED = 2 };
typedef void (*Callback)(OSThread *, OSThread *);
static Callback OSi_SystemCallbackInSwitchThread;
static struct { Callback mSwitchCallback; OSThread *mCurrentThread; } OSi_ThreadInfo;
static int s_irq_disabled;
static sem_t retired;
static void *hapi_sem_new(void) { sem_init(&retired, 0, 0); return &retired; }
#define hapi_sem_post sem_post
#define hapi_sem_wait sem_wait
#define hapi_thread_exit() pthread_exit(NULL)
#define hapi_mutex_lock(m) ((void)0)
#define hapi_mutex_unlock(m) ((void)0)
#define stop_guest_if_requested() ((void)0)
""" + section("typedef struct HostThread", "#define t_self") + """
static _Thread_local HostThread *t_self;
static HostThread *host_of(OSThread *thread) { return &s_threads[1]; }
static void start_host(HostThread *host) { abort(); }
""" + section("static void *s_retired;", "static void stop_guest_if_requested") + section(
    "static void switch_to(OSThread *current, OSThread *next) {", "void OSi_RescheduleThread(void) {"
) + """
static OSThread tcp, main_thread;
static void *worker(void *unused) {
    t_self = &s_threads[0];
    switch_to(&tcp, &main_thread);
    abort(); // a destroyed worker must never resume guest code
}
int main(void) {
    sem_t run, ready;
    sem_init(&run, 0, 0);
    sem_init(&ready, 0, 0);
    s_threads[1] = (HostThread){.thread=&main_thread, .run=&ready, .started=true};
    for (int i=0; i<100; ++i) {
        pthread_t thread;
        tcp.mState = 1;
        s_threads[0] = (HostThread){.thread=&tcp, .run=&run, .started=true};
        assert(!pthread_create(&thread, NULL, worker, NULL));
        sem_wait(&ready);
        tcp.mState = THREAD_STATE_FINISHED;
        port_os_retire_thread(&tcp);
        assert(!s_threads[0].thread && !s_threads[0].started);
        assert(!pthread_join(thread, NULL));
        assert(sem_trywait(&run) == -1);
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "restart"
    subprocess.run(["cc", "-pthread", "-O2", "-x", "c", "-", "-o", exe],
                   input=program, text=True, check=True)
    subprocess.run([exe], cwd=tmp, check=True, timeout=10)
