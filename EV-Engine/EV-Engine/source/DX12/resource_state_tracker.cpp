
#include <DX12/dx12_includes.h>

#include <DX12/resource_state_tracker.h>

#include <DX12/command_list.h>
#include <resources/resource.h>

using namespace EV;

// Static definitions.
std::mutex ResourceStateTracker::m_globalMutex;
bool ResourceStateTracker::m_isLocked = false;
ResourceStateTracker::ResourceStateMap ResourceStateTracker::m_globalResourceState;

namespace
{
    // The base state of a command list's final-state entry that was created by a single-subresource transition: the
    // list has not seen the other subresources, so their state is the GLOBAL one (resolved at submission), not COMMON.
    // Not a valid combination of D3D12_RESOURCE_STATES flags. (Fix B, 2026-12-08: GenerateMips on a panorama in UAV
    // got a COMMON-to-UAV barrier for mip 1, D3D12 ERROR #527.)
    constexpr D3D12_RESOURCE_STATES g_unknownState = static_cast<D3D12_RESOURCE_STATES>(0xFFFFFFFF);

    // Mips × array slices × planes (D3D12 subresource indexing).
    UINT GetSubresourceCount(ID3D12Resource* resource)
    {
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        resource->GetDevice(IID_PPV_ARGS(&device));
        return CD3DX12_RESOURCE_DESC(resource->GetDesc()).Subresources(device.Get());
    }
}

ResourceStateTracker::ResourceStateTracker()
{
}

ResourceStateTracker::~ResourceStateTracker()
{
}

void ResourceStateTracker::AddTransitionBarrier(const D3D12_RESOURCE_BARRIER& barrier)
{
    // Two transitions of the same subresource in one batch (nothing executes between them) are merged into
    // one; the debug layer warns about separate barrier descs for the same subresource. The search stops at
    // UAV/aliasing barriers so a transition is never moved across one.
    for (auto iter = m_resourceBarriers.rbegin(); iter != m_resourceBarriers.rend(); ++iter)
    {
        if (iter->Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)
        {
            break;
        }
        if (iter->Transition.pResource == barrier.Transition.pResource &&
            iter->Transition.Subresource == barrier.Transition.Subresource)
        {
            iter->Transition.StateAfter = barrier.Transition.StateAfter;
            if (iter->Transition.StateBefore == iter->Transition.StateAfter)
            {
                m_resourceBarriers.erase(std::next(iter).base());
            }
            return;
        }
    }
    m_resourceBarriers.push_back(barrier);
}

void ResourceStateTracker::ResourceBarrier(const D3D12_RESOURCE_BARRIER& barrier)
{
    if (barrier.Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)
    {
        const D3D12_RESOURCE_TRANSITION_BARRIER& transitionBarrier = barrier.Transition;

        // First check if there is already a known "final" state for the given resource.
        // If there is, the resource has been used on the command list before and
        // already has a known state within the command list execution.
        const UINT subresource = transitionBarrier.Subresource;
        const auto iter = m_finalResourceState.find(transitionBarrier.pResource);
        if (iter != m_finalResourceState.end())
        {
            auto& resourceState = iter->second;
            if (subresource == D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES &&
                (!resourceState.subresourceState.empty() || resourceState.state == g_unknownState))
            {
                // Subresources in different (or unknown) states: one barrier per subresource. Every index, not only
                // the ones in the map: the others are in the base state. One this list hasn't touched yet becomes a
                // pending barrier (resolved against the global state; nothing earlier in the list used it).
                const UINT count = GetSubresourceCount(transitionBarrier.pResource);
                for (UINT i = 0; i < count; ++i)
                {
                    const D3D12_RESOURCE_STATES finalState = resourceState.GetSubresourceState(i);
                    D3D12_RESOURCE_BARRIER newBarrier = barrier;
                    newBarrier.Transition.Subresource = i;
                    if (finalState == g_unknownState)
                    {
                        m_pendingResourceBarriers.push_back(newBarrier);
                    }
                    else if (transitionBarrier.StateAfter != finalState)
                    {
                        newBarrier.Transition.StateBefore = finalState;
                        AddTransitionBarrier(newBarrier);
                    }
                }
            }
            else
            {
                const D3D12_RESOURCE_STATES finalState = resourceState.GetSubresourceState(subresource);
                if (finalState == g_unknownState)
                {
                    // First use of this subresource in the list: pending, like a resource's first use.
                    m_pendingResourceBarriers.push_back(barrier);
                }
                else if (transitionBarrier.StateAfter != finalState)
                {
                    // Push a new transition barrier with the correct before state.
                    D3D12_RESOURCE_BARRIER newBarrier = barrier;
                    newBarrier.Transition.StateBefore = finalState;
                    AddTransitionBarrier(newBarrier);
                }
            }
        }
        else // In this case, the resource is being used on the command list for the first time.
        {
            // Add a pending barrier. The pending barriers will be resolved
            // before the command list is executed on the command queue.
            m_pendingResourceBarriers.push_back(barrier);
            if (subresource != D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES)
            {
                m_finalResourceState[transitionBarrier.pResource].state = g_unknownState; // the other subresources
            }
        }

        // Push the final known state (possibly replacing the previously known state for the subresource).
        m_finalResourceState[transitionBarrier.pResource].SetSubresourceState(subresource, transitionBarrier.StateAfter);
    }
    else
    {
        // Just push non-transition barriers to the resource barriers array.
        m_resourceBarriers.push_back(barrier);
    }
}

void ResourceStateTracker::TransitionResource(ID3D12Resource* resource, D3D12_RESOURCE_STATES stateAfter, UINT subResource)
{
    if (resource)
    {
        ResourceBarrier(CD3DX12_RESOURCE_BARRIER::Transition(resource, D3D12_RESOURCE_STATE_COMMON, stateAfter, subResource));
    }
}

void ResourceStateTracker::TransitionResource(const Resource& resource, D3D12_RESOURCE_STATES stateAfter, UINT subResource)
{
    TransitionResource(resource.GetD3D12Resource().Get(), stateAfter, subResource);
}

void ResourceStateTracker::UAVBarrier(const Resource* resource)
{
    ID3D12Resource* pResource = resource != nullptr ? resource->GetD3D12Resource().Get() : nullptr;

    ResourceBarrier(CD3DX12_RESOURCE_BARRIER::UAV(pResource));
}

void ResourceStateTracker::AliasBarrier(const Resource* resourceBefore, const Resource* resourceAfter)
{
    ID3D12Resource* pResourceBefore = resourceBefore != nullptr ? resourceBefore->GetD3D12Resource().Get() : nullptr;
    ID3D12Resource* pResourceAfter = resourceAfter != nullptr ? resourceAfter->GetD3D12Resource().Get() : nullptr;

    ResourceBarrier(CD3DX12_RESOURCE_BARRIER::Aliasing(pResourceBefore, pResourceAfter));
}

void ResourceStateTracker::FlushResourceBarriers(const std::shared_ptr<CommandList>& commandList)
{
    assert(commandList);

    UINT numBarriers = static_cast<UINT>(m_resourceBarriers.size());
    if (numBarriers > 0)
    {
        auto d3d12CommandList = commandList->GetCommandList();
        d3d12CommandList->ResourceBarrier(numBarriers, m_resourceBarriers.data());
        m_resourceBarriers.clear();
    }
}

uint32_t ResourceStateTracker::FlushPendingResourceBarriers(const std::shared_ptr<CommandList>& commandList)
{
    assert(m_isLocked);
    assert(commandList);


    // Resolve the pending resource barriers by checking the global state of the 
    // (sub)resources. Add barriers if the pending state and the global state do
    //  not match.
    ResourceBarriers resourceBarriers;
    // Reserve enough space (worst-case, all pending barriers).
    resourceBarriers.reserve(m_pendingResourceBarriers.size());

    for (auto pendingBarrier : m_pendingResourceBarriers)
    {
        if (pendingBarrier.Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)  // Only transition barriers should be pending...
        {
            auto pendingTransition = pendingBarrier.Transition;

            const auto& iter = m_globalResourceState.find(pendingTransition.pResource);
            if (iter != m_globalResourceState.end())
            {
                // If all subresources are being transitioned, and there are multiple
                // subresources of the resource that are in a different state...
                auto& resourceState = iter->second;
                if (pendingTransition.Subresource == D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES &&
                    !resourceState.subresourceState.empty())
                {
                    // Transition every subresource, also those not in the map (they are in the base state).
                    const UINT count = GetSubresourceCount(pendingTransition.pResource);
                    for (UINT i = 0; i < count; ++i)
                    {
                        const D3D12_RESOURCE_STATES globalState = resourceState.GetSubresourceState(i);
                        if (pendingTransition.StateAfter != globalState)
                        {
                            D3D12_RESOURCE_BARRIER newBarrier = pendingBarrier;
                            newBarrier.Transition.Subresource = i;
                            newBarrier.Transition.StateBefore = globalState;
                            resourceBarriers.push_back(newBarrier);
                        }
                    }
                }
                else
                {
                    // No (sub)resources need to be transitioned. Just add a single transition barrier (if needed).
                    auto globalState = (iter->second).GetSubresourceState(pendingTransition.Subresource);
                    if (pendingTransition.StateAfter != globalState)
                    {
                        // Fix-up the before state based on current global state of the resource.
                        pendingBarrier.Transition.StateBefore = globalState;
                        resourceBarriers.push_back(pendingBarrier);
                    }
                }
            }
        }
    }

    UINT numBarriers = static_cast<UINT>(resourceBarriers.size());
    if (numBarriers > 0)
    {
        auto d3d12CommandList = commandList->GetCommandList();
        d3d12CommandList->ResourceBarrier(numBarriers, resourceBarriers.data());
    }

    m_pendingResourceBarriers.clear();

    return numBarriers;
}

void ResourceStateTracker::CommitFinalResourceStates()
{
    assert(m_isLocked);

    // Commit final resource states to the global resource state array (map). An entry that only knows some
    // subresources (unknown base) is merged: the others keep their global state.
    for (const auto& resourceState : m_finalResourceState)
    {
        if (resourceState.second.state != g_unknownState)
        {
            m_globalResourceState[resourceState.first] = resourceState.second;
            continue;
        }
        auto& globalState = m_globalResourceState[resourceState.first];
        for (const auto& subresourceState : resourceState.second.subresourceState)
        {
            globalState.SetSubresourceState(subresourceState.first, subresourceState.second);
        }
    }

    m_finalResourceState.clear();
}

void ResourceStateTracker::Reset()
{
    // Reset the pending, current, and final resource states.
    m_pendingResourceBarriers.clear();
    m_resourceBarriers.clear();
    m_finalResourceState.clear();
}

bool ResourceStateTracker::GetResourceState(ID3D12Resource* resource, D3D12_RESOURCE_STATES& state,
    std::map<UINT, D3D12_RESOURCE_STATES>& subresourceStates) const
{
    const auto finalIter = m_finalResourceState.find(resource);
    if (finalIter != m_finalResourceState.end() && finalIter->second.state != g_unknownState)
    {
        state = finalIter->second.state;
        subresourceStates = finalIter->second.subresourceState;
        return true;
    }

    std::lock_guard<std::mutex> lock(m_globalMutex);
    if (finalIter != m_finalResourceState.end())
    {
        // Only some subresources are known in this list: the global state, overlaid with this list's.
        const auto globalIter = m_globalResourceState.find(resource);
        state = globalIter != m_globalResourceState.end() ? globalIter->second.state : D3D12_RESOURCE_STATE_COMMON;
        subresourceStates = globalIter != m_globalResourceState.end() ? globalIter->second.subresourceState
                                                                       : std::map<UINT, D3D12_RESOURCE_STATES>{};
        for (const auto& subresourceState : finalIter->second.subresourceState)
        {
            subresourceStates[subresourceState.first] = subresourceState.second;
        }
        return true;
    }
    const auto globalIter = m_globalResourceState.find(resource);
    if (globalIter != m_globalResourceState.end())
    {
        state = globalIter->second.state;
        subresourceStates = globalIter->second.subresourceState;
        return true;
    }
    return false;
}

void ResourceStateTracker::Lock()
{
    m_globalMutex.lock();
    m_isLocked = true;
}

void ResourceStateTracker::Unlock()
{
    // Clear the flag while still holding the mutex: clearing it afterwards could overwrite the flag
    // of another thread that has just taken the lock.
    m_isLocked = false;
    m_globalMutex.unlock();
}

void ResourceStateTracker::AddGlobalResourceState(ID3D12Resource* resource, D3D12_RESOURCE_STATES state)
{
    if (resource != nullptr)
    {
        std::lock_guard<std::mutex> lock(m_globalMutex);
        m_globalResourceState[resource].SetSubresourceState(D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, state);
    }
}

void ResourceStateTracker::RemoveGlobalResourceState(ID3D12Resource* resource)
{
    if (resource != nullptr)
    {
        std::lock_guard<std::mutex> lock(m_globalMutex);
        m_globalResourceState.erase(resource);
    }
}