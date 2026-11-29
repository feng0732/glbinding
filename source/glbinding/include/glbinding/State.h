
#pragma once


#include <glbinding/AbstractState.h>


namespace glbinding
{


/**
*  @brief
*    The State class represents the configuration of a function for one thread.
*    This includes the driver function pointer (is allowed to differ between contexts) and the callback mask
*/
class GLBINDING_API State : public AbstractState
{
public:
    /**
    *  @brief
    *    Constructor
    */
    State() = default;

    /**
    *  @brief
    *    Resolve a function and save its address
    *
    *  @param[in] name
    *    Name of the function to be resolved
    *
    *  @remark
    *    If the function could not be resolved, the resolution is only retried
    *    after the function resolution source was updated (see Binding::initialize).
    */
    virtual void resolve(const char * name) override;
};


} // namespace glbinding