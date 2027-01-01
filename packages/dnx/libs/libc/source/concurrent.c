/*==============================================================================
@file   concurrent.c

@author Daniel Zorychta

@brief  Concurrency functions (mutex, semaphore, queue).

        MIT License

        Copyright (C) 2025 Daniel Zorychta <daniel.zorychta@gmail.com>

        Permission is hereby granted, free of charge, to any person obtaining
        a copy of this software and associated documentation files (the
        "Software"), to deal in the Software without restriction, including
        without limitation the rights to use, copy, modify, merge, publish,
        distribute, sublicense, and/or sell copies of the Software, and to
        permit persons to whom the Software is furnished to do so, subject to
        the following conditions:

        The above copyright notice and this permission notice shall be included
        in all copies or substantial portions of the Software.

        THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
        OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
        FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
        THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
        OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
        ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
        OTHER DEALINGS IN THE SOFTWARE.

==============================================================================*/

/*==============================================================================
  Include files
==============================================================================*/
#include <dnx/thread.h>
#include <stdlib.h>
#include <stdio.h>
#include <assert.h>
#include <sys/stat.h>
#include <stdatomic.h>
#include "libc/source/syscall.h"
#include "libc/source/atomic.h"
#include "libc/include/dnx/os.h"
#include "libc/include/unistd.h"

/*==============================================================================
  Local macros
==============================================================================*/

/*==============================================================================
  Local object types
==============================================================================*/
struct _libc_mutex {
        int fd;
};

struct _libc_sem {
        int fd;
};

struct _libc_queue {
        int fd;
};

/**
 * @brief dnx RTOS application context.
 */
typedef struct {
        void **global_ref;
        void **app_ctx_ref;
        int *errno_ref;
} dnxrtctx_t;

/**
 * @brief Process attributes passed to the syscall.
 */
typedef struct {
        void (*at_init)(void *); //!< function called at init before main()
        void *at_init_ctx;       //!< context of at_init function
        void (*at_exit)(void);   //!< function called at return from main()
        const char *cwd;         //!< working directory path
        size_t app_ctx_size;     //!< size of application context object
        int fd_stdin;            //!< stdin file descriptor (major)
        int fd_stdout;           //!< stdin file descriptor (major)
        int fd_stderr;           //!< stdin file descriptor (major)
        const char *p_stdin;     //!< stdin  file path (minor)
        const char *p_stdout;    //!< stdout file path (minor)
        const char *p_stderr;    //!< stderr file path (minor)
        i16_t priority;          //!< process priority
        bool detached;           //!< independent process (no parent)
        bool set_credentials;    //!< use uid and gid (only root), otherwise credentials of creator
        uid_t uid;               //!< user ID of process
        gid_t gid;               //!< group ID of process
} _syscall_process_attr_t;

static_assert(sizeof(futex_t) >= sizeof(atomic_flag), "");

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local objects
==============================================================================*/

/*==============================================================================
  Exported objects
==============================================================================*/

/*==============================================================================
  External objects
==============================================================================*/
extern void _libc_stdio_exit(void);

/*==============================================================================
  Function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief  Function return pointer to application global variables.
 *
 * @return Global variables pointer.
 */
//==============================================================================
void *_libc_global_get(void)
{
        dnxrtctx_t dnxctx;
        _libc_syscall(_LIBC_SYS_GETRUNTIMECTX, &dnxctx);
        return *dnxctx.global_ref;
}

//==============================================================================
/**
 * @brief  Function return pointer to errno variable.
 *
 * @return Errno variable pointer.
 */
//==============================================================================
int *_libc_errno_get(void)
{
        dnxrtctx_t dnxctx;
        _libc_syscall(_LIBC_SYS_GETRUNTIMECTX, &dnxctx);
        return dnxctx.errno_ref;
}

//==============================================================================
/**
 * @brief  Function return pointer to errno variable (called by newlib).
 *
 * @note   Math functions of newlib (e.g. log(), pow(), acos()) set errno by this
 *         function. The newlib version uses static data (_impure_ptr) that are
 *         not initialized in the appset (RAM address 0), so errno was written to
 *         random address.
 *
 * @return Errno variable pointer.
 */
//==============================================================================
int *__errno(void)
{
        return _libc_errno_get();
}

//==============================================================================
/**
 * @brief  Function return application context variable.
 *
 * @return Application context variable pointer.
 */
//==============================================================================
void *_libc_appctx_get(void)
{
        dnxrtctx_t dnxctx;
        _libc_syscall(_LIBC_SYS_GETRUNTIMECTX, &dnxctx);
        return *dnxctx.app_ctx_ref;
}

//==============================================================================
/**
 * @brief  Setup stdio by libc.
 *
 * @param  arg          context argument
 */
//==============================================================================
static void process_at_init(void *arg)
{
        (void)arg;
        struct stat buf;

        if (fstat(0, &buf) == 0) {
                stdin = fdopen(0, "r");
        }

        if (fstat(1, &buf) == 0) {
                stdout = fdopen(1, "r");
        }

        if (fstat(2, &buf) == 0) {
                stderr = fdopen(2, "r");
                if (stderr) {
                        // stderr is never buffered (also when redirected to regular file)
                        setvbuf(stderr, NULL, _IONBF, 0);
                }
        }
}

//==============================================================================
/**
 * @brief  Function called at return from main(): buffered data of streams is
 *         written.
 */
//==============================================================================
static void process_at_exit(void)
{
        _libc_stdio_exit();
}

//==============================================================================
/**
 * @brief  Create new process.
 *
 * @param  cmd          command
 * @param  attr         process attributes
 * @param  set_cred     use uid and gid
 * @param  uid          user ID
 * @param  gid          group ID
 *
 * @return On success PID is returned, otherwise 0.
 */
//==============================================================================
static pid_t create_process(const char *cmd, const process_attr_t *attr, bool set_cred, uid_t uid, gid_t gid)
{
        pid_t pid = 0;

        _syscall_process_attr_t sys_attr;
        sys_attr.fd_stdin = attr->fd_stdin;
        sys_attr.fd_stdout = attr->fd_stdout;
        sys_attr.fd_stderr = attr->fd_stderr;
        sys_attr.p_stdin = attr->p_stdin;
        sys_attr.p_stdout = attr->p_stdout;
        sys_attr.p_stderr = attr->p_stderr;
        sys_attr.cwd = attr->cwd;
        sys_attr.detached = attr->detached;
        sys_attr.priority = attr->priority;
        sys_attr.set_credentials = set_cred;
        sys_attr.uid = uid;
        sys_attr.gid = gid;
        sys_attr.at_init = process_at_init;
        sys_attr.at_init_ctx = (void *)attr;
        sys_attr.at_exit = process_at_exit;
        sys_attr.app_ctx_size = sizeof(_libc_app_ctx_t);

        // keep _syscall_process_attr_t as small as possible because is stored
        // on stack.
        static_assert(sizeof(_libc_app_ctx_t) < 128, "_libc_app_ctx_t is bigger than 128 bytes!");

        // child process can use the same files: buffered data is written before
        fflush(NULL);

        int err = _libc_syscall(_LIBC_SYS_PROCESSCREATE, cmd, &sys_attr, &pid);
        return err ? 0 : pid;
}

//==============================================================================
/**
 * @brief  Create new process.
 *
 * @param  cmd          command
 * @param  attr         process attributes
 *
 * @return On success PID is returned, otherwise 0.
 */
//==============================================================================
pid_t process_create(const char *cmd, const process_attr_t *attr)
{
        return create_process(cmd, attr, false, 0, 0);
}

//==============================================================================
/**
 * @brief  Create new process with selected user and group ID (only root).
 *
 * @param  cmd          command
 * @param  attr         process attributes
 * @param  uid          user ID
 * @param  gid          group ID
 *
 * @return On success PID is returned, otherwise 0.
 */
//==============================================================================
pid_t process_create_as(const char *cmd, const process_attr_t *attr, uid_t uid, gid_t gid)
{
#if __LIBC_PERMISSIONS_ENABLE__ == _YES_
        return create_process(cmd, attr, true, uid, gid);
#else
        (void)cmd;
        (void)attr;
        (void)uid;
        (void)gid;
        errno = ENOSYS;
        return 0;
#endif
}

//==============================================================================
/**
 * @brief  Function open new mutex.
 *
 * @param  type         mutex type
 * @param  flags        O-flags
 *
 * @return On success semaphore descriptor is returned.
 * On error, <b>-1</b> is returned, and <b>errno</b>
 * is set appropriately.
 *
 * @see close()
 */
//==============================================================================
int mut_open(enum mutex_type type, int flags)
{
        int fd;
        int err = _libc_syscall(_LIBC_SYS_MUTEXOPEN, &type, &fd, &flags);
        return err ? -1 : fd;
}

//==============================================================================
/**
 * @brief  Function lock selected mutex.
 *
 * @param  fd           mutex descriptor
 * @param  timeout      wait timeout in milliseconds
 *
 * @return On success 0 is returned.
 * On error, <b>-1</b> is returned, and <b>errno</b>
 * is set appropriately.
 */
//==============================================================================
int mut_lock(int fd, u32_t timeout)
{
        int err = _libc_syscall(_LIBC_SYS_MUTEXLOCK, &fd, &timeout);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  Function unlock selected mutex.
 *
 * @param  fd           mutex descriptor
 *
 * @return On success 0 is returned.
 * On error, <b>-1</b> is returned, and <b>errno</b>
 * is set appropriately.
 */
//==============================================================================
int mut_unlock(int fd)
{
        int err = _libc_syscall(_LIBC_SYS_MUTEXUNLOCK, &fd);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  Function create new mutex object by using descriptor.
 *
 * @param  fd           mutex descriptor
 *
 * @return On success, pointer to the mutex object is returned. On error,
 * <b>NULL</b> pointer is returned.
 */
//==============================================================================
mutex_t *mutex_new_fd(int fd)
{
        if (fd < 0) {
                errno = EINVAL;
                return NULL;
        }

        mutex_t *mutex = malloc(sizeof(*mutex));
        if (mutex) {
                mutex->fd = fd;
        }

        return mutex;
}

//==============================================================================
/**
 * @brief Function creates new mutex object.
 *
 * The function mutex_new() creates new mutex of type <i>type</i>.
 * Two types of mutex can be created: @ref MUTEX_TYPE_RECURSIVE and
 * @ref MUTEX_TYPE_NORMAL.
 *
 * @param type          mutex type
 *
 * @exception | @ref EINVAL
 * @exception | @ref ENOMEM
 * @exception | @ref ESRCH
 *
 * @return On success, pointer to the mutex object is returned. On error,
 * <b>NULL</b> pointer is returned.
 */
//==============================================================================
mutex_t *mutex_new(enum mutex_type type)
{
        int fd = mut_open(type, 0);

        mutex_t *mutex = mutex_new_fd(fd);
        if (!mutex && (fd >= 0)) {
                close(fd);
        }

        return mutex;
}

//==============================================================================
/**
 * @brief  Function return descriptor of selected mutex object.
 *
 * @param  mutext       mutex object
 *
 * @return Mutex descriptor.
 */
//==============================================================================
int mutex_getd(mutex_t *mutex)
{
        if (mutex && mutex->fd) {
                return mutex->fd;
        } else {
                return -1;
        }
}

//==============================================================================
/**
 * @brief Function delete mutex object.
 *
 * The function mutex_delete() delete created mutex pointed by <i>mutex</i>.
 *
 * @param mutex         mutex
 *
 * @exception | @ref ESRCH
 * @exception | @ref ENOENT
 * @exception | @ref EFAULT
 */
//==============================================================================
void mutex_delete(mutex_t *mutex)
{
        if (mutex && (mutex->fd >= 0)) {
                close(mutex->fd);
                free(mutex);
        }
}

//==============================================================================
/**
 * @brief Function lock mutex object for current thread.
 *
 * The function mutex_lock() lock mutex pointed by <i>mutex</i>. If
 * mutex is locked by other thread then system try to lock mutex by <i>timeout</i>
 * milliseconds. If mutex is recursive then task can lock mutex recursively, and
 * the same times shall be unlocked. If normal mutex is used then task can lock
 * mutex only one time (not recursively).
 *
 * @param mutex     mutex
 * @param timeout   timeout
 *
 * @exception | @ref EINVAL
 * @exception | @ref ETIME
 *
 * @return If mutex is locked then <b>true</b> is returned. If mutex is used or
 * timeout occur or object is incorrect, then <b>false</b> is returned.
 */
//==============================================================================
bool mutex_lock(mutex_t *mutex, const u32_t timeout)
{
        bool locked = false;

        if (mutex && (mutex->fd >= 0)) {
                locked = mut_lock(mutex->fd, timeout) == 0;
        }

        return locked;
}

//==============================================================================
/**
 * @brief Function unlocks earlier locked object.
 *
 * The function mutex_unlock() unlock mutex pointed by <i>mutex</i>.
 *
 * @param mutex         mutex
 *
 * @exception | @ref EBUSY
 * @exception | @ref EINVAL
 *
 * @return If mutex is unlocked then <b>true</b> is returned. If mutex is not
 * unlocked or object is incorrect then <b>false</b> is returned.
 */
//==============================================================================
bool mutex_unlock(mutex_t *mutex)
{
        bool unlocked = false;

        if (mutex && (mutex->fd >= 0)) {
                unlocked = mut_unlock(mutex->fd) == 0;
        }

        return unlocked;
}

//==============================================================================
/**
 * @brief Function open new semaphore.
 *
 * @param ctr_max       max count value (1 for binary)
 * @param ctr_init      initial value (0 or 1 for binary)
 *
 * @exception | @ref EINVAL
 * @exception | @ref ENOMEM
 * @exception | @ref ESRCH
 *
 * @return On success semaphore descriptor is returned.
 * On error, <b>-1</b> is returned, and <b>errno</b>
 * is set appropriately.
 *
 * @see close()
 */
//==============================================================================
int sem_open(size_t ctr_max, size_t ctr_init, int flags)
{
        int fd;
        int err = _libc_syscall(_LIBC_SYS_SEMAPHOREOPEN, &ctr_max, &ctr_init, &fd, &flags);
        return err ? -1 : fd;
}

//==============================================================================
/**
 * @brief  Function wait for semaphore.
 *
 * @param  fd           semaphore descriptor
 * @param  timeout      wait timeout in milliseconds
 *
 * @return On success 0 is returned.
 * On error, <b>-1</b> is returned, and <b>errno</b>
 * is set appropriately.
 */
//==============================================================================
int sem_wait(int fd, u32_t timeout)
{
        int err = _libc_syscall(_LIBC_SYS_SEMAPHOREWAIT, &fd, &timeout);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  Function signal semaphore.
 *
 * @param  fd           semaphore descriptor
 *
 * @return On success 0 is returned.
 * On error, <b>-1</b> is returned, and <b>errno</b>
 * is set appropriately.
 */
//==============================================================================
int sem_signal(int fd)
{
        int err = _libc_syscall(_LIBC_SYS_SEMAPHORESIGNAL, &fd);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  Function get semaphore value.
 *
 * @param  fd           semaphore descriptor
 * @param  ctr          counter value
 *
 * @return On success semaphore value is returned.
 * On error, <b>-1</b> is returned, and <b>errno</b> is set appropriately.
 */
//==============================================================================
int sem_getvalue(int fd)
{
        if (fd < 0) {
                errno = EINVAL;
                return -1;
        }

        size_t ctr;
        int err = _libc_syscall(_LIBC_SYS_SEMAPHOREGETVALUE, &fd, &ctr);
        return err ? -1 : (int)ctr;
}

//==============================================================================
/**
 * @brief  Function create new semaphore object by using descriptor.
 *
 * @param  fd           semaphore descriptor
 *
 * @return Semaphore object.
 */
//==============================================================================
sem_t *semaphore_new_fd(int fd)
{
        if (fd < 0) {
                errno = EINVAL;
                return NULL;
        }

        sem_t *sem = malloc(sizeof(*sem));
        if (sem) {
                sem->fd = fd;
        }

        return sem;
}

//==============================================================================
/**
 * @brief Function create new semaphore.
 *
 * The function semaphore_new() creates new semaphore object. The
 * semaphore can be counting or binary. If counting then <i>cnt_max</i>
 * is bigger that 2. The <i>cnt_init</i> is an initial value of semaphore.
 * Semaphore can be used for task synchronization.
 *
 * @param ctr_max       max count value (1 for binary)
 * @param ctr_init      initial value (0 or 1 for binary)
 *
 * @exception | @ref EINVAL
 * @exception | @ref ENOMEM
 * @exception | @ref ESRCH
 *
 * @return On success pointer to semaphore object is returned.
 * On error, <b>NULL</b> pointer is returned, and <b>errno</b>
 * is set appropriately.
 */
//==============================================================================
sem_t *semaphore_new(const size_t ctr_max, const size_t ctr_init)
{
        int fd = sem_open(ctr_max, ctr_init, 0);

        sem_t *sem = semaphore_new_fd(fd);
        if (!sem && (fd >= 0)) {
                close(fd);
        }

        return sem;
}

//==============================================================================
/**
 * @brief Function delete created semaphore.
 *
 * The function semaphore_delete() removes created semaphore pointed by
 * <i>sem</i>. Be aware that if semaphore was removed when tasks use it, then
 * process starvation can occur on tasks which wait for semaphore signal.
 *
 * @param sem           semaphore object pointer
 *
 * @exception | @ref ESRCH
 * @exception | @ref ENOENT
 * @exception | @ref EFAULT
 */
//==============================================================================
void semaphore_delete(sem_t *sem)
{
        if (sem && (sem->fd >= 0)) {
                close(sem->fd);
                free(sem);
        }
}

//==============================================================================
/**
 * @brief Function wait for semaphore.
 *
 * The function semaphore_wait() waits for semaphore signal pointed by
 * <i>sem</i> by <i>timeout</i> milliseconds. If semaphore was signaled then
 * <b>true</b> is returned, otherwise (timeout) <b>false</b>. When <i>timeout</i>
 * value is set to 0 then semaphore is polling without timeout.
 *
 * @param sem           semaphore object pointer
 * @param timeout       timeout value in milliseconds
 *
 * @exception | @ref EINVAL
 * @exception | @ref ETIME
 *
 * @return On success, <b>true</b> is returned. On timeout or if semaphore is
 * not signaled or object is invalid <b>false</b> is returned.
 *
 * @b Example
 * @code
        #include <dnx/thread.h>
        #include <stdbool.h>
        #include <errno.h>
        #include <stdlib.h>

        // ...

        errno = 0;
        sem_t *sem = semaphore_new(1, 0); // binary semaphore
        if (sem == NULL) {
                perror("Semaphore error");
                abort();
        }

        // ...

        void thread2(void *arg)
        {
                while (true) {
                        // this task will wait for semaphore signal
                        semaphore_wait(sem, MAX_DELAY_MS);

                        // ...
                }
        }

        void thread1(void *arg)
        {
                while (true) {
                       // ...

                       // this task signal to thread2 that can execute part of code
                       semaphore_signal(sem);
                }
        }

        // ...

   @endcode
 *
 * @see semaphore_signal()
 */
//==============================================================================
bool semaphore_wait(sem_t *sem, const u32_t timeout)
{
        bool ready = false;

        if (sem && (sem->fd >= 0)) {
                ready = sem_wait(sem->fd, timeout) == 0;
        }

        return ready;
}

//==============================================================================
/**
 * @brief Function signal semaphore.
 *
 * The function semaphore_signal() signals semaphore pointed by <i>sem</i>.
 *
 * @param sem           semaphore object pointer
 *
 * @exception | @ref EBUSY
 * @exception | @ref EINVAL
 *
 * @return On corrected signaling, <b>true</b> is returned. If semaphore cannot
 * be signaled or object is invalid then <b>false</b> is returned.
 *
 * @b Example
 * @code
        #include <dnx/thread.h>
        #include <stdbool.h>

        // ...

        sem_t *sem = semaphore_new(1, 0);

        // ...

        void thread2(void *arg)
        {
                while (true) {
                        // this task will wait for semaphore signal
                        semaphore_wait(sem, MAX_DELAY_MS);

                        // ...
                }
        }

        void thread1(void *arg)
        {
                while (true) {
                       // ...

                       // this task signal to thread2 that can execute part of code
                       semaphore_signal(sem);
                }
        }

        // ...

   @endcode
 *
 * @see semaphore_wait()
 */
//==============================================================================
bool semaphore_signal(sem_t *sem)
{
        bool signalled = false;

        if (sem && (sem->fd >= 0)) {
                signalled = sem_signal(sem->fd) == 0;
        }

        return signalled;
}

//==============================================================================
/**
 * @brief Function get counter value of semaphore.
 *
 * The function get value of semaphore pointed by <i>sem</i>. The counter value
 * is modified by semaphore_wait() and semaphore_signal() family functions.
 *
 * @param sem           semaphore object pointer
 *
 * @exception | @ref EINVAL
 *
 * @return On success return counter value, on error -1 is returned.
 *
 * @b Example
 * @code
        // ...

        int value = semaphore_get_value(sem);
        if (value > 0) {
                // ...
        }

        // ...

   @endcode
 *
 * @see semaphore_signal(), semaphore_wait()
 */
//==============================================================================
int semaphore_get_value(sem_t *sem)
{
        int value = -1;

        if (sem && (sem->fd >= 0)) {
                value = sem_getvalue(sem->fd);
        }

        return value;
}

//==============================================================================
/**
 * @brief  Function get semaphore descriptor.
 *
 * @param  sem          semaphore object
 *
 * @return File descriptor.
 */
//==============================================================================
int semaphore_getd(sem_t *sem)
{
        if (sem && (sem->fd >= 0)) {
                return sem->fd;
        } else {
                return -1;
        }
}

//==============================================================================
/**
 * @brief Open new queue descriptor.
 *
 * @param length        queue length
 * @param item_size     size of item
 * @param flags         flags
 *
 * @return On success queue descriptor is returned.
 * On error, <b>-1</b> is returned, and <b>errno</b> is set appropriately.
 *
 * @see close()
 */
//==============================================================================
int q_open(size_t length, size_t item_size, int flags)
{
        int fd;
        int err = _libc_syscall(_LIBC_SYS_QUEUEOPEN, &length, &item_size, &fd, &flags);
        return err ? -1 : fd;
}

//==============================================================================
/**
 * @brief Function removes all items from queue.
 *
 * The function queue_reset() reset the selected queue pointed by
 * <i>fd</i>.
 *
 * @param fd        queue descriptor
 *
 * @exception | @ref EBUSY
 * @exception | @ref EINVAL
 *
 * @return On success true is returned, otherwise false.
 */
//==============================================================================
int q_reset(int fd)
{
        int err = _libc_syscall(_LIBC_SYS_QUEUERESET, &fd);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief Function writes value to queue.
 *
 * The function q_send() send specified item pointed by <i>item</i>
 * to queue pointed by <i>fd</i>. If queue is full then system try to send
 * item for <i>timeout</i> milliseconds. If <i>timeout</i> is set to zero then
 * sending is aborted immediately if queue is full, and <b>false</b> value is
 * returned.
 *
 * @param fd        queue descriptor
 * @param item      item to send
 * @param timeout   send timeout (0 for polling)
 *
 * @exception | @ref EINVAL
 * @exception | @ref ENOSPC
 *
 * @return On success, <b>true</b> is returned. On error, <b>false</b> is returned.
 */
//==============================================================================
int q_send(int fd, const void *item, u32_t timeout)
{
        int err = _libc_syscall(_LIBC_SYS_QUEUESEND, &fd, item, &timeout);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief Function receives item from queue.
 *
 * The function q_recv() receive top item from queue pointed by
 * <i>fd</i> and copy it to the item pointed by <i>item</i>. The item is
 * removed from queue. Try of receive is doing for time <i>timeout</i>. If item
 * was successfully received, then <b>true</b> is returned, otherwise <b>false</b>.
 *
 * @param fd            queue descriptor
 * @param item          item destination
 * @param timeout       send timeout (0 for polling)
 *
 * @exception | @ref EINVAL
 * @exception | @ref EAGAIN
 *
 * @return On success, <b>true</b> is returned. On error, <b>false</b> is returned.
 */
//==============================================================================
int q_recv(int fd, void *item, u32_t timeout)
{
        int err = _libc_syscall(_LIBC_SYS_QUEUERECEIVE, &fd, item, &timeout);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief Function receives item from queue without remove.
 *
 * The function q_recv_peek() is similar to q_recv(),
 * expect that top item is not removed from the queue.
 *
 * @param fd            queue descriptor
 * @param item          item destination
 * @param timeout       send timeout (0 for polling)
 *
 * @exception | @ref EINVAL
 * @exception | @ref EAGAIN
 *
 * @return On success, <b>true</b> is returned. On error, <b>false</b> is returned.
 */
//==============================================================================
int q_recv_peek(int fd, void *item, u32_t timeout)
{
        int err = _libc_syscall(_LIBC_SYS_QUEUERECEIVEPEEK, &fd, item, &timeout);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief Function returns number of items stored in queue.
 *
 * The function q_items() returns a number of items
 * stored in the queue pointed by <i>fd</i>.
 *
 * @param fd            queue descriptor
 *
 *
 * @exception | @ref EINVAL
 *
 * @return Number of items stored in the queue. On error, -1 is returned.
 */
//==============================================================================
int q_items(int fd)
{
        size_t count = 0;
        int err = _libc_syscall(_LIBC_SYS_QUEUEITEMSCOUNT, &fd, &count);
        return err ? -1 : (int)count;
}

//==============================================================================
/**
 * @brief Function returns available space in queue.
 *
 * The function q_space() returns a number of free
 * items available in the queue pointed by <i>fd</i>.
 *
 * @param fd            queue descriptor
 *
 * @exception | @ref EINVAL
 *
 * @return Number of free items available in the queue. On error, -1 is returned.
 */
//==============================================================================
int q_space(int fd)
{
        size_t count = 0;
        int err = _libc_syscall(_LIBC_SYS_QUEUEFREESPACE, &fd, &count);
        return err ? -1 : (int)count;
}

//==============================================================================
/**
 * @brief  Create new queue object by using existing queue descriptor.
 *
 * @param  fd           queue descriptor
 *
 * @return On success returns pointer to the created object or <b>NULL</b> on
 * error.
 */
//==============================================================================
queue_t *queue_new_fd(int fd)
{
        if (fd < 0) {
                errno = EINVAL;
                return NULL;
        }

        queue_t *queue = malloc(sizeof(*queue));
        if (queue) {
                queue->fd = fd;
        }

        return queue;
}

//==============================================================================
/**
 * @brief Function creates new queue object.
 *
 * The function queue_new() create new queue with length <i>length</i>
 * of item size <i>item_size</i>. Returns pointer to the created object or
 * <b>NULL</b> on error. Both, <i>length</i> and <i>item_size</i> cannot be zero.
 *
 * @param length        queue length
 * @param item_size     size of item
 *
 * @exception | @ref EINVAL
 * @exception | @ref ENOMEM
 * @exception | @ref ESRCH
 *
 * @return On success returns pointer to the created object or <b>NULL</b> on
 * error.
 */
//==============================================================================
queue_t *queue_new(const size_t length, const size_t item_size)
{
        int fd = q_open(length, item_size, 0);

        queue_t *queue = queue_new_fd(fd);
        if (!queue && (fd >= 0)) {
                close(fd);
        }

        return queue;
}

//==============================================================================
/**
 * @brief  Get queue descriptor.
 *
 * @param  queue        queue object
 *
 * @return Queue descriptor.
 */
//==============================================================================
int queue_getd(queue_t *queue)
{
        if (queue && (queue->fd >= 0)) {
                return queue->fd;
        } else {
                return -1;
        }
}

//==============================================================================
/**
 * @brief Function deletes queue object.
 *
 * The function queue_delete() deletes the created queue pointed by
 * <i>queue</i>. Make sure that neither task use queue before delete.
 *
 * @param queue         queue object
 *
 * @exception | @ref ESRCH
 * @exception | @ref ENOENT
 * @exception | @ref EFAULT
 */
//==============================================================================
void queue_delete(queue_t *queue)
{
        if (queue && (queue->fd >= 0)) {
                close(queue->fd);
                free(queue);
        }
}

//==============================================================================
/**
 * @brief Function removes all items from queue.
 *
 * The function queue_reset() reset the selected queue pointed by
 * <i>queue</i>.
 *
 * @param queue         queue object
 *
 * @exception | @ref EBUSY
 * @exception | @ref EINVAL
 *
 * @return On success true is returned, otherwise false.
 */
//==============================================================================
bool queue_reset(queue_t *queue)
{
        bool done = false;

        if (queue && (queue->fd >= 0)) {
                done = q_reset(queue->fd) == 0;
        }

        return done;
}

//==============================================================================
/**
 * @brief Function writes value to queue.
 *
 * The function queue_send() send specified item pointed by <i>item</i>
 * to queue pointed by <i>queue</i>. If queue is full then system try to send
 * item for <i>timeout</i> milliseconds. If <i>timeout</i> is set to zero then
 * sending is aborted immediately if queue is full, and <b>false</b> value is
 * returned.
 *
 * @param queue     queue object
 * @param item      item to send
 * @param timeout   send timeout (0 for polling)
 *
 * @exception | @ref EINVAL
 * @exception | @ref ENOSPC
 *
 * @return On success, <b>true</b> is returned. On error, <b>false</b> is returned.
 */
//==============================================================================
bool queue_send(queue_t *queue, const void *item, const u32_t timeout)
{
        bool done = false;

        if (queue && (queue->fd >= 0)) {
                done = q_send(queue->fd, item, timeout) == 0;
        }

        return done;
}

//==============================================================================
/**
 * @brief Function receives item from queue.
 *
 * The function queue_receive() receive top item from queue pointed by
 * <i>queue</i> and copy it to the item pointed by <i>item</i>. The item is
 * removed from queue. Try of receive is doing for time <i>timeout</i>. If item
 * was successfully received, then <b>true</b> is returned, otherwise <b>false</b>.
 *
 * @param queue         queue object
 * @param item          item destination
 * @param timeout       send timeout (0 for polling)
 *
 * @exception | @ref EINVAL
 * @exception | @ref EAGAIN
 *
 * @return On success, <b>true</b> is returned. On error, <b>false</b> is returned.
 */
//==============================================================================
bool queue_receive(queue_t *queue, void *item, const u32_t timeout)
{
        bool done = false;

        if (queue && (queue->fd >= 0)) {
                done = q_recv(queue->fd, item, timeout) == 0;
        }

        return done;
}

//==============================================================================
/**
 * @brief Function receives item from queue without remove.
 *
 * The function queue_receive_peek() is similar to queue_receive(),
 * expect that top item is not removed from the queue.
 *
 * @param queue         queue object
 * @param item          item destination
 * @param timeout       send timeout (0 for polling)
 *
 * @exception | @ref EINVAL
 * @exception | @ref EAGAIN
 *
 * @return On success, <b>true</b> is returned. On error, <b>false</b> is returned.
 */
//==============================================================================
bool queue_receive_peek(queue_t *queue, void *item, const u32_t timeout)
{
        bool done = false;

        if (queue && (queue->fd >= 0)) {
                done = q_recv_peek(queue->fd, item, timeout) == 0;
        }

        return done;
}

//==============================================================================
/**
 * @brief Function returns number of items stored in queue.
 *
 * The function queue_get_number_of_items() returns a number of items
 * stored in the queue pointed by <i>queue</i>.
 *
 * @param queue         queue object
 *
 * @exception | @ref EINVAL
 *
 * @return Number of items stored in the queue. On error, -1 is returned.
 */
//==============================================================================
int queue_get_number_of_items(queue_t *queue)
{
        int items = -1;

        if (queue && (queue->fd >= 0)) {
                items = q_items(queue->fd);
        }

        return items;
}

//==============================================================================
/**
 * @brief Function returns available space in queue.
 *
 * The function queue_get_space_available() returns a number of free
 * items available in the queue pointed by <i>queue</i>.
 *
 * @param queue         queue object
 *
 * @exception | @ref EINVAL
 *
 * @return Number of free items available in the queue. On error, -1 is returned.
 */
//==============================================================================
int queue_get_space_available(queue_t *queue)
{
        int items = -1;

        if (queue && (queue->fd >= 0)) {
                items = q_space(queue->fd);
        }

        return items;
}

//==============================================================================
/**
 * @brief  Futex initialization.
 *
 * @param  futex        futex object
 */
//==============================================================================
void futex_init(futex_t *futex)
{
        atomic_flag_clear(futex);
}

//==============================================================================
/**
 * @brief  Futex lock.
 *
 * @param  futex        futex object
 * @param  timeout      timeout in milliseconds
 *
 * @return If futex is locked then <b>true</b> is returned. If futex is used or
 * timeout occur or object is incorrect, then <b>false</b> is returned.
 */
//==============================================================================
bool futex_lock(futex_t *futex, u32_t timeout)
{
        clock_t tref = get_uptime_ms();

        while (_libc_atomic_flag_test_and_set(futex)) {

                if ((timeout != WAIT_FOREVER_MS) and (get_uptime_ms() - tref >= timeout)) {
                        errno = ETIME;
                        return false;
                } else {
                        msleep(0);
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief  Futex unlock.
 *
 * @param  futex        futex object
 */
//==============================================================================
void futex_unlock(futex_t *futex)
{
        atomic_flag_clear_explicit(futex, memory_order_release);
}

/*==============================================================================
  End of file
==============================================================================*/
