
#include <gmock/gmock.h>

#include <glbinding/glbinding.h>
#include <glbinding/getProcAddress.h>
#include <glbinding/Binding.h>


namespace
{


void dummyFunction()
{
}


int & resolverCallCount()
{
    static int count = 0;

    return count;
}


glbinding::ProcAddress countingGetProcAddress(const char * /*name*/)
{
    ++resolverCallCount();

    return &dummyFunction;
}


} // namespace


class ReloadGLLibrary_test : public testing::Test
{
public:
};


TEST(ReloadGLLibrary_test, UnloadAndReloadPlatformLibrary)
{
    ASSERT_TRUE(glbinding::unloadGLLibrary());

    if (!glbinding::reloadGLLibrary())
    {
        SUCCEED() << "No platform OpenGL library available on this system.";
        return;
    }

    // After the reload, entry points are resolved from the reloaded module
    const auto address = glbinding::getProcAddress("glGetString");

    EXPECT_NE(nullptr, address);

    // The binding layer remains in a reloadable state
    EXPECT_TRUE(glbinding::unloadGLLibrary());
    EXPECT_TRUE(glbinding::reloadGLLibrary());

    EXPECT_NE(nullptr, glbinding::getProcAddress("glGetString"));
}


TEST(ReloadGLLibrary_test, InvalidatesCachedFunctionAddresses)
{
    resolverCallCount() = 0;

    const auto context = static_cast<glbinding::ContextHandle>(0x4461);

    glbinding::initialize(context, &countingGetProcAddress, true, true);

    const auto resolvedCount = resolverCallCount();

    ASSERT_GT(resolvedCount, 0);

    glbinding::reloadGLLibrary();

    // The previously cached function addresses must not be used anymore:
    // re-resolving has to query the function pointer resolver again
    glbinding::resolveFunctions();

    EXPECT_GT(resolverCallCount(), resolvedCount);

    glbinding::releaseContext(context);
}


TEST(ReloadGLLibrary_test, KeepsApplicationProvidedResolverResults)
{
    const auto context = static_cast<glbinding::ContextHandle>(0x4462);

    glbinding::initialize(context, &countingGetProcAddress, true, true);

    const auto addressBefore = glbinding::Binding::GetError.address();

    glbinding::reloadGLLibrary();

    // The application-provided resolver is still in place and yields the same results
    const auto addressAfter = glbinding::Binding::GetError.address();

    EXPECT_EQ(addressBefore, addressAfter);
    EXPECT_EQ(reinterpret_cast<glbinding::ProcAddress>(&dummyFunction), addressAfter);

    glbinding::releaseContext(context);
}
