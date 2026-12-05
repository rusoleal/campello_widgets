#include <campello_widgets/ui/gesture_arena_manager.hpp>

#include <algorithm>

namespace systems::leal::campello_widgets
{

    void GestureArenaEntry::resolve(GestureDisposition disposition)
    {
        manager_.resolve(pointer_id_, member_, disposition);
    }

    // -------------------------------------------------------------------------

    GestureArenaEntry GestureArenaManager::add(int32_t pointer_id, GestureArenaMember* member)
    {
        arenas_[pointer_id].members.push_back(member);
        return GestureArenaEntry(*this, pointer_id, member);
    }

    void GestureArenaManager::close(int32_t pointer_id)
    {
        auto it = arenas_.find(pointer_id);
        if (it == arenas_.end())
            return; // already resolved

        ArenaState& state = it->second;
        state.is_open     = false;
        tryToResolveArena(pointer_id, state);
    }

    void GestureArenaManager::sweep(int32_t pointer_id)
    {
        auto it = arenas_.find(pointer_id);
        if (it == arenas_.end())
            return; // already resolved

        ArenaState state = std::move(it->second);
        arenas_.erase(it);

        if (state.members.empty())
            return;

        std::vector<Call> calls;
        calls.reserve(state.members.size());
        calls.push_back({ state.members.front(), true });
        for (size_t i = 1; i < state.members.size(); ++i)
            calls.push_back({ state.members[i], false });
        deliver(pointer_id, std::move(calls));
    }

    void GestureArenaManager::deliver(int32_t pointer_id, std::vector<Call> calls)
    {
        // Registered while delivering, so a member destroyed by an earlier
        // callback (removeMember() from its destructor) is skipped, not
        // called through a dangling pointer.
        struct Registration
        {
            std::vector<std::vector<Call>*>& list;
            ~Registration() { list.pop_back(); }
        } registration{ delivering_ };
        delivering_.push_back(&calls);

        for (size_t i = 0; i < calls.size(); ++i)
        {
            GestureArenaMember* member = calls[i].member;
            if (!member) continue;
            calls[i].member = nullptr;  // delivered
            if (calls[i].accept)
                member->acceptGesture(pointer_id);
            else
                member->rejectGesture(pointer_id);
        }
    }

    void GestureArenaManager::resolve(int32_t pointer_id, GestureArenaMember* member, GestureDisposition disposition)
    {
        auto it = arenas_.find(pointer_id);
        if (it == arenas_.end())
            return; // already resolved

        ArenaState& state = it->second;
        state.members.erase(std::remove(state.members.begin(), state.members.end(), member), state.members.end());

        if (disposition == GestureDisposition::rejected)
        {
            member->rejectGesture(pointer_id);
            if (!state.is_open)
                tryToResolveArena(pointer_id, state);
            return;
        }

        // accepted
        if (state.eager_winner)
        {
            // Someone already claimed an eager win for this pointer; a later
            // accept from another member loses immediately.
            member->rejectGesture(pointer_id);
            return;
        }

        if (state.is_open)
        {
            state.eager_winner = member;
        }
        else
        {
            resolveInFavorOf(pointer_id, state, member);
        }
    }

    void GestureArenaManager::tryToResolveArena(int32_t pointer_id, ArenaState& state)
    {
        // eager_winner takes priority even if it has already been removed
        // from `members` (resolve() removes accepting members immediately).
        if (state.eager_winner)
        {
            resolveInFavorOf(pointer_id, state, state.eager_winner);
        }
        else if (state.members.size() == 1)
        {
            GestureArenaMember* winner = state.members.front();
            arenas_.erase(pointer_id);
            deliver(pointer_id, { { winner, true } });
        }
        else if (state.members.empty())
        {
            arenas_.erase(pointer_id);
        }
    }

    void GestureArenaManager::removeMember(GestureArenaMember* member) noexcept
    {
        for (auto& [id, state] : arenas_)
        {
            auto& members = state.members;
            members.erase(
                std::remove(members.begin(), members.end(), member),
                members.end());
            if (state.eager_winner == member)
                state.eager_winner = nullptr;
        }
        for (auto* calls : delivering_)
            for (auto& call : *calls)
                if (call.member == member)
                    call.member = nullptr;
    }

    void GestureArenaManager::resolveInFavorOf(int32_t pointer_id, ArenaState& state, GestureArenaMember* member)
    {
        std::vector<Call> calls;
        calls.reserve(state.members.size() + 1);
        for (auto* m : state.members)
            if (m != member)
                calls.push_back({ m, false });
        calls.push_back({ member, true });

        arenas_.erase(pointer_id);

        deliver(pointer_id, std::move(calls));
    }

} // namespace systems::leal::campello_widgets
