#include <gmock/gmock.h>

#include <cstring>

#include <glbinding/glbinding.h>
#include <glbinding/Binding.h>
#include <glbinding/CallbackMask.h>
#include <glbinding/gl/gl.h>


// Some OpenGL entry points can only be resolved after the context is fully
// prepared. If the resolution source of the current context is updated via
// glbinding::initialize, previously missing entry points have to recover
// using the new source - without re-resolving already bound entry points,
// without affecting other contexts, and without endlessly re-resolving
// entry points that stay missing.

namespace
{

void fakeGlClear() {}
void fakeGlClearReplacement() {}
void fakeGlBindBuffer(gl::GLenum, gl::GLuint) {}

int bindBufferQueries = 0;

// Resolution source before the context is fully prepared:
// glBindBuffer is not resolvable yet, glClear is.
glbinding::ProcAddress resolverBefore(const char * name)
{
    if (std::strcmp(name, "glBindBuffer") == 0)
    {
        ++bindBufferQueries;
        return nullptr;
    }
    if (std::strcmp(name, "glClear") == 0)
    {
        return reinterpret_cast<glbinding::ProcAddress>(&fakeGlClear);
    }
    return nullptr;
}

// Updated resolution source: glBindBuffer is available now.
// glClear would resolve to a different address - it must NOT be re-resolved.
glbinding::ProcAddress resolverAfter(const char * name)
{
    if (std::strcmp(name, "glBindBuffer") == 0)
    {
        ++bindBufferQueries;
        return reinterpret_cast<glbinding::ProcAddress>(&fakeGlBindBuffer);
    }
    if (std::strcmp(name, "glClear") == 0)
    {
        return reinterpret_cast<glbinding::ProcAddress>(&fakeGlClearReplacement);
    }
    return nullptr;
}

class DelayedBinding_test : public testing::Test
{
public:
    void SetUp() override
    {
        bindBufferQueries = 0;
    }
};

} // namespace

TEST_F(DelayedBinding_test, RecoversMissingEntriesOnResolutionSourceUpdate)
{
    glbinding::initialize(101, &resolverBefore, true, true);

    ASSERT_EQ(reinterpret_cast<glbinding::ProcAddress>(&fakeGlClear), glbinding::Binding::Clear.address());
    ASSERT_EQ(nullptr, glbinding::Binding::BindBuffer.address());

    glbinding::initialize(101, &resolverAfter, true, true);

    // the previously missing entry recovers using the new resolution source
    EXPECT_EQ(reinterpret_cast<glbinding::ProcAddress>(&fakeGlBindBuffer), glbinding::Binding::BindBuffer.address());
    // the already resolved entry is left untouched
    EXPECT_EQ(reinterpret_cast<glbinding::ProcAddress>(&fakeGlClear), glbinding::Binding::Clear.address());

    glbinding::releaseContext(101);
}

TEST_F(DelayedBinding_test, RecoveryIsLimitedToTheReinitializedContext)
{
    glbinding::initialize(102, &resolverBefore, true, true);
    glbinding::initialize(103, &resolverBefore, true, true);

    ASSERT_EQ(nullptr, glbinding::Binding::BindBuffer.address());

    // recover context 102 only
    glbinding::initialize(102, &resolverAfter, true, true);
    ASSERT_NE(nullptr, glbinding::Binding::BindBuffer.address());

    // context 103 still resolves to missing
    glbinding::useContext(103);
    EXPECT_EQ(nullptr, glbinding::Binding::BindBuffer.address());

    glbinding::releaseContext(102);
    glbinding::releaseContext(103);
}

TEST_F(DelayedBinding_test, LazyCallPathAndExplicitResolutionAgreeOnRecovery)
{
    // lazy binding: resolution happens on first use
    glbinding::initialize(104, &resolverBefore, true, false);
    ASSERT_EQ(nullptr, glbinding::Binding::BindBuffer.address());

    // updating the resolution source without immediate resolution ...
    glbinding::initialize(104, &resolverAfter, true, false);

    // ... recovers the entry on the lazy call path ...
    EXPECT_EQ(reinterpret_cast<glbinding::ProcAddress>(&fakeGlBindBuffer), glbinding::Binding::BindBuffer.address());

    // ... and explicit resolution gives the same availability
    glbinding::initialize(105, &resolverBefore, true, false);
    ASSERT_EQ(nullptr, glbinding::Binding::BindBuffer.address());

    glbinding::initialize(105, &resolverAfter, true, false);
    glbinding::resolveFunctions();

    EXPECT_EQ(reinterpret_cast<glbinding::ProcAddress>(&fakeGlBindBuffer), glbinding::Binding::BindBuffer.address());

    glbinding::releaseContext(104);
    glbinding::releaseContext(105);
}

TEST_F(DelayedBinding_test, StablyMissingEntryIsNotResolvedRepeatedly)
{
    glbinding::initialize(106, &resolverBefore, true, true);

    ASSERT_EQ(nullptr, glbinding::Binding::BindBuffer.address());

    const auto queriesAfterInit = bindBufferQueries;

    for (int i = 0; i < 16; ++i)
    {
        glbinding::Binding::BindBuffer.address();
    }

    // a stably missing entry is not resolved over and over again
    EXPECT_EQ(queriesAfterInit, bindBufferQueries);

    glbinding::releaseContext(106);
}

TEST_F(DelayedBinding_test, UnresolvedNotificationAndDefaultReturnAreKeptWhileMissing)
{
    bool unresolvedNotified = false;

    glbinding::setUnresolvedCallback([&unresolvedNotified](const glbinding::AbstractFunction &) {
        unresolvedNotified = true;
    });

    glbinding::initialize(107, &resolverBefore, true, true);
    glbinding::setCallbackMask(glbinding::CallbackMask::Unresolved);

    // must not crash, must notify, must return the default value
    gl::glBindBuffer(gl::GL_ARRAY_BUFFER, 0);

    EXPECT_TRUE(unresolvedNotified);

    glbinding::setUnresolvedCallback(nullptr);
    glbinding::releaseContext(107);
}
