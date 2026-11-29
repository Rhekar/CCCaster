#include "DllPacingTrace.hpp"

#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace PacingTrace
{

namespace
{

struct Row
{
    uint32_t index = 0, frame = 0;
    int64_t start = 0, pollEnd = 0, updateStart = 0, prepStart = 0, drawStart = 0, presentStart = 0, presentEnd = 0, limiterEnter = 0, limiterExit = 0;
    int64_t arrival = 0, saveTicks = 0;
    int64_t callbackEnd = 0, gameLoopStart = 0, inputMapStart = 0;
    int64_t peekTicks = 0, dispatchTicks = 0, dispatchMaxTicks = 0;
    uint32_t callbacks = 0, peeks = 0, dispatches = 0, dispatchMaxMessage = 0;
    uint32_t polls = 0, rollbackDepth = 0;
    uint8_t kind = 0, waited = 0, delay = 0, rollback = 0, limiterMode = 0xFF, gameState = 0;
};

// About 36 minutes of frames at 60 FPS, allocated only when tracing is on.
const size_t capacity = 1 << 17;

// Arrival times and row lookups by frame number, for frames up to ~68 s apart.
const uint32_t ringSize = 4096;

struct Arrival { uint32_t index = 0, frame = 0; int64_t qpc = 0; };

struct State
{
    std::vector<Row> rows;
    size_t current = SIZE_MAX, flushed = 0;
    Arrival arrivals[ringSize];
    size_t rowForFrame[ringSize];
    uint32_t remoteIndex = 0, remoteEnd = 0;
    int64_t peekBegin = 0, dispatchBegin = 0;
    uint32_t dispatchMessage = 0;
    bool headerWritten = false;

    State()
    {
        rows.reserve ( capacity );
        for ( size_t& row : rowForFrame )
            row = SIZE_MAX;
    }
};

State *state()
{
    static State *instance = []() -> State * {
        const char *setting = std::getenv ( "CCCASTER_PACING_TRACE" );
        return !setting || std::strcmp ( setting, "0" ) != 0 ? new State() : nullptr;
    }();
    return instance;
}

Row *currentRow()
{
    State *s = state();
    if ( !s || s->current == SIZE_MAX )
        return 0;
    return &s->rows[s->current];
}

} // namespace

int64_t now()
{
    LARGE_INTEGER counter;
    QueryPerformanceCounter ( &counter );
    return counter.QuadPart;
}

bool enabled()
{
    return state() != 0;
}

void frameStart ( uint32_t index, uint32_t frame, FrameKind kind, uint8_t delay, uint8_t rollback, uint8_t gameState )
{
    State *s = state();
    if ( !s )
        return;

    if ( s->rows.size() >= capacity )
    {
        s->current = SIZE_MAX;
        return;
    }

    Row row;
    row.start = now();
    row.index = index;
    row.frame = frame;
    row.kind = kind;
    row.delay = delay;
    row.rollback = rollback;
    row.gameState = gameState;

    const Arrival& arrival = s->arrivals[frame % ringSize];
    if ( kind == NormalFrame && arrival.qpc && arrival.index == index && arrival.frame == frame )
        row.arrival = arrival.qpc;

    s->current = s->rows.size();
    s->rows.push_back ( row );

    if ( kind == NormalFrame )
        s->rowForFrame[frame % ringSize] = s->current;
}

void pollDone ( bool waited, uint32_t polls )
{
    if ( Row *row = currentRow() )
    {
        row->pollEnd = now();
        row->waited = waited;
        row->polls = polls;
    }
}

void addSaveTicks ( int64_t ticks )
{
    if ( Row *row = currentRow() )
        row->saveTicks += ticks;
}

void rollback ( uint32_t depth )
{
    if ( Row *row = currentRow() )
        row->rollbackDepth = depth;
}

void remoteEndFrame ( uint32_t index, uint32_t endFrame )
{
    State *s = state();
    if ( !s )
        return;

    if ( index != s->remoteIndex )
    {
        s->remoteIndex = index;
        s->remoteEnd = 0;
    }

    if ( endFrame <= s->remoteEnd )
        return;

    const int64_t qpc = now();

    // Only the newest ringSize frames can still be looked up.
    uint32_t frame = s->remoteEnd;
    if ( endFrame - frame > ringSize )
        frame = endFrame - ringSize;

    for ( ; frame < endFrame; ++frame )
    {
        Arrival& arrival = s->arrivals[frame % ringSize];
        arrival.index = index;
        arrival.frame = frame;
        arrival.qpc = qpc;

        const size_t rowIndex = s->rowForFrame[frame % ringSize];
        if ( rowIndex == SIZE_MAX || rowIndex >= s->rows.size() )
            continue;

        Row& row = s->rows[rowIndex];
        if ( row.index == index && row.frame == frame && !row.arrival )
            row.arrival = qpc;
    }

    s->remoteEnd = endFrame;
}

void updateStart()
{
    if ( Row *row = currentRow() )
        row->updateStart = now();
}

void prepStart()
{
    if ( Row *row = currentRow() )
        row->prepStart = now();
}

void drawStart()
{
    if ( Row *row = currentRow() )
        row->drawStart = now();
}

void callbackEnd()
{
    if ( Row *row = currentRow() )
    {
        row->callbackEnd = now();
        ++row->callbacks;
    }
}

void peekStart()
{
    if ( State *s = state() )
        s->peekBegin = now();
}

void peekEnd()
{
    State *s = state();
    Row *row = currentRow();
    if ( !s || !row || !s->peekBegin )
        return;

    row->peekTicks += now() - s->peekBegin;
    ++row->peeks;
    s->peekBegin = 0;
}

void dispatchStart ( uint32_t message )
{
    if ( State *s = state() )
    {
        s->dispatchBegin = now();
        s->dispatchMessage = message;
    }
}

void dispatchEnd()
{
    State *s = state();
    Row *row = currentRow();
    if ( !s || !row || !s->dispatchBegin )
        return;

    const int64_t ticks = now() - s->dispatchBegin;
    row->dispatchTicks += ticks;
    ++row->dispatches;
    if ( ticks > row->dispatchMaxTicks )
    {
        row->dispatchMaxTicks = ticks;
        row->dispatchMaxMessage = s->dispatchMessage;
    }
    s->dispatchBegin = 0;
}

void gameLoopStart()
{
    if ( Row *row = currentRow() )
        row->gameLoopStart = now();
}

void inputMapStart()
{
    if ( Row *row = currentRow() )
        row->inputMapStart = now();
}

void presentStart()
{
    if ( Row *row = currentRow() )
        row->presentStart = now();
}

void presentEnd()
{
    if ( Row *row = currentRow() )
        row->presentEnd = now();
}

void limiterEnter ( uint8_t mode )
{
    if ( Row *row = currentRow() )
    {
        row->limiterEnter = now();
        row->limiterMode = mode;
    }
}

void limiterExit()
{
    if ( Row *row = currentRow() )
        row->limiterExit = now();
}

bool currentFrame ( uint32_t& index, uint32_t& frame )
{
    const Row *row = currentRow();
    if ( !row )
        return false;

    index = row->index;
    frame = row->frame;
    return true;
}

void flush ( const std::string& path )
{
    State *s = state();
    if ( !s || s->flushed >= s->rows.size() )
        return;

    FILE *file = std::fopen ( path.c_str(), "a" );
    if ( !file )
        return;

    if ( !s->headerWritten )
    {
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency ( &frequency );
        std::fprintf ( file, "# session qpc_frequency=%lld\n", ( long long ) frequency.QuadPart );
        std::fprintf ( file, "kind,index,frame,start,poll_end,update_start,prep_start,draw_start,present_start,present_end,limiter_enter,limiter_exit,arrival,save_ticks,"
                       "polls,waited,rollback_depth,delay,rollback,limiter_mode,state,"
                       "callback_end,game_loop_start,input_map_start,callbacks,peeks,peek_ticks,dispatches,dispatch_ticks,"
                       "dispatch_max_ticks,dispatch_max_message\n" );
        s->headerWritten = true;
    }

    // Called at round end and on exit. An input that arrives after its row was
    // written leaves that row's arrival at 0.
    for ( size_t i = s->flushed; i < s->rows.size(); ++i )
    {
        const Row& r = s->rows[i];
        std::fprintf ( file, "%u,%u,%u,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%u,%u,%u,%u,%u,%u,%u,%lld,%lld,%lld,%u,%u,%lld,%u,%lld,%lld,0x%04x\n",
                       r.kind, r.index, r.frame, ( long long ) r.start, ( long long ) r.pollEnd,
                       ( long long ) r.updateStart, ( long long ) r.prepStart, ( long long ) r.drawStart,
                       ( long long ) r.presentStart, ( long long ) r.presentEnd, ( long long ) r.limiterEnter, ( long long ) r.limiterExit, ( long long ) r.arrival,
                       ( long long ) r.saveTicks, r.polls, r.waited, r.rollbackDepth, r.delay, r.rollback,
                       r.limiterMode, r.gameState, ( long long ) r.callbackEnd, ( long long ) r.gameLoopStart,
                       ( long long ) r.inputMapStart, r.callbacks, r.peeks, ( long long ) r.peekTicks, r.dispatches,
                       ( long long ) r.dispatchTicks, ( long long ) r.dispatchMaxTicks, r.dispatchMaxMessage );
    }

    std::fclose ( file );
    s->flushed = s->rows.size();

    // Flushes happen when a round ends; later presents belong to no row.
    s->current = SIZE_MAX;
}

} // namespace PacingTrace
