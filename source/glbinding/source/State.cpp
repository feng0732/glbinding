
#include <glbinding/State.h>

#include <glbinding/Binding.h>


namespace glbinding
{


void State::resolve(const char * name)
{
    const auto generation = Binding::currentResolutionGeneration();

    if (m_initialized && m_resolutionGeneration == generation)
    {
        // The address was already queried using the current resolution source.
        // A missing entry is only queried again after the resolution source
        // was updated, avoiding repeated resolution of a stably missing entry.
        return;
    }

    m_address = Binding::resolveFunction(name);
    m_initialized = true;
    m_resolutionGeneration = generation;
}


} // namespace glbinding