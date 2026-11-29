#include "EventManager.hpp"
#include "TimerManager.hpp"
#include "SocketManager.hpp"
#include "ControllerManager.hpp"
#include "Logger.hpp"

#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>

using namespace std;


#define DEFAULT_TIMEOUT_MILLISECONDS ( 1000 )


void EventManager::checkEvents ( uint64_t timeout )
{
    if ( ! _running )
        return;

    ASSERT ( TimerManager::get().isInitialized() == true );
    ASSERT ( SocketManager::get().isInitialized() == true );

    TimerManager::get().check();

    if ( ! _running )
        return;

    if ( TimerManager::get().getNextExpiry() != UINT64_MAX )
    {
        uint64_t newTimeout = 1;

        if ( TimerManager::get().getNextExpiry() > TimerManager::get().getNow() )
            newTimeout = TimerManager::get().getNextExpiry() - TimerManager::get().getNow();

        if ( newTimeout < timeout )
            timeout = newTimeout;
    }

    ASSERT ( timeout > 0 );

    SocketManager::get().check ( timeout );
}

void EventManager::eventLoop()
{
    if ( TimerManager::get().isHiRes() )
    {
        timeBeginPeriod ( 1 ); // for select, see comment in SocketManager

        while ( _running )
        {
            Sleep ( 1 );
            checkEvents ( DEFAULT_TIMEOUT_MILLISECONDS );
        }

        timeEndPeriod ( 1 ); // for select, see comment in SocketManager
    }
    else
    {
        timeBeginPeriod ( 1 ); // for timeGetTime AND select

        while ( _running )
        {
            Sleep ( 1 );
            checkEvents ( DEFAULT_TIMEOUT_MILLISECONDS );
        }

        timeEndPeriod ( 1 ); // for timeGetTime AND select
    }
}

EventManager::EventManager() {}

bool EventManager::poll ( uint64_t timeout )
{
    if ( ! _running )
        return false;

    ASSERT ( timeout > 0 );

    uint64_t now = TimerManager::get().getNow ( true );
    const uint64_t end = now + timeout;

    timeBeginPeriod ( 1 ); // for select, see comment in SocketManager

    //while ( now < end )
    do { // do while instead of while allows this to work even when poll is 0
        checkEvents ( end - now );

        if ( ! _running )
            break;

        now = TimerManager::get().getNow ( true );
    } while ( now < end );

    timeEndPeriod ( 1 ); // for select, see comment in SocketManager

    if ( _running )
        return true;

    LOG ( "Finished polling" );

    // LOG ( "Joining reaper thread" );
    // _reaperThread.join();
    // LOG ( "Joined reaper thread" );

    return false;
}

bool EventManager::pollPending ( uint64_t waitTimeout )
{
    if ( ! _running )
        return false;

    timeBeginPeriod ( 1 ); // for select, see comment in SocketManager

    // One select, which returns at the first readable socket or due timer
    if ( waitTimeout > 0 )
        checkEvents ( waitTimeout );

    if ( _running )
        TimerManager::get().check();

    // Each pass processes every ready socket. Leave additional arrivals for the next poll.
    const unsigned maxDrainPasses = 8;
    for ( unsigned pass = 0; pass < maxDrainPasses && _running; ++pass )
        if ( !SocketManager::get().checkReady() )
            break;

    timeEndPeriod ( 1 ); // for select, see comment in SocketManager

    if ( _running )
        return true;

    LOG ( "Finished polling" );
    return false;
}

void EventManager::startPolling()
{
    _running = true;

    LOG ( "Starting polling" );
}

void EventManager::start()
{
    _running = true;

    LOG ( "Starting event loop" );

    eventLoop();

    LOG ( "Finished event loop" );

    stop();
}

void EventManager::stop()
{
    LOG ( "Stopping everything" );

    _running = false;

    // LOG ( "Joining reaper thread" );
    // _reaperThread.join();
    // LOG ( "Joined reaper thread" );
}

void EventManager::release()
{
    LOG ( "Releasing everything" );

    _running = false;

    LOG ( "Releasing reaper thread" );

    _reaperThread.release();
}

EventManager& EventManager::get()
{
    static EventManager instance;
    return instance;
}

void EventManager::ReaperThread::run()
{
    for ( ;; )
    {
        ThreadPtr thread = zombieThreads.pop();

        LOG ( "Joining %08x", thread.get() );

        if ( thread )
            thread->join();
        else
            return;

        LOG ( "Joined %08x", thread.get() );
    }
}

void EventManager::ReaperThread::join()
{
    zombieThreads.push ( ThreadPtr() );
    Thread::join();
    zombieThreads.clear();
}

void EventManager::addThread ( const shared_ptr<Thread>& thread )
{
    _reaperThread.start();
    _reaperThread.zombieThreads.push ( thread );
}
