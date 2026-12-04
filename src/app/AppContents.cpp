// An object's contents in the app (click action Open): asked of its
// region, shown on the notice page, copied into a new folder of ours.

#include "App.hpp"

#include "viewer/core/Log.hpp"

namespace viewer
{

bool App::hasContents(const world::Object& prim) const
{
    if(!world_ || prim.type != world::ObjectType::Prim)
    {
        return false;
    }
    const world::Object& root = ObjectView::linkRoot(prim, *world_);
    return root.parentId == 0 && (root.updateFlags & world::kFlagInventoryEmpty) == 0;
}

void App::openContents(const world::Object& prim)
{
    if(!session_ || !world_ || !session_->login() || !hasContents(prim))
    {
        return;
    }
    // The root's (the official viewer opens the whole object's).
    const world::Object& root = ObjectView::linkRoot(prim, *world_);
    const ObjectInfo* info = objectProperties_.get(*session_, root.region, root.localId, root.id);
    // (Whose it is from its properties: not known yet, as another's.)
    objectContents_.open(root.region, root.localId, root.id, info ? info->name : std::string(),
                         info && info->owner == session_->login()->agentId, callNow());
    log::info("contents: asking what's in {}", root.id.toString());
}

void App::updateContents()
{
    const double now = callNow();
    objectContents_.update(now);
    if(const auto ask = objectContents_.takeAsk())
    {
        session_->requestTaskInventory(ask->region, ask->localId);
    }
    if(const auto xfer = objectContents_.takeXfer())
    {
        session_->requestXfer(xfer->region, xfer->id, xfer->filename);
    }
    const auto& c = objectContents_.current();
    for(const uint32_t packet : objectContents_.takeConfirms())
    {
        if(c)
        {
            session_->confirmXferPacket(c->region, objectContents_.xferId(), packet);
        }
    }
    // Copying: its folder, at the top of our inventory, then the items.
    if(const auto name = objectContents_.takeFolderWanted())
    {
        const std::optional<Uuid> root = systemFolder(-1, 1e9);
        if(!root || !ais_ || !ais_->available())
        {
            objectContents_.folderMade(std::nullopt, now);
        }
        else
        {
            const Uuid id = Uuid::random();
            ais_->createFolder(
                *root, id, *name,
                [this, id, parent = *root](bool ok, const inventory::Model::Merged& merged)
                {
                    // Ours, or (if it named it itself) the one new beside it.
                    std::optional<Uuid> made;
                    for(const Uuid& f : merged.folders)
                    {
                        if(f == id)
                        {
                            made = f;
                        }
                        else if(!made && f != parent)
                        {
                            made = f;
                        }
                    }
                    objectContents_.folderMade(ok ? made : std::nullopt, callNow());
                });
        }
    }
    for(const ObjectContents::Move& move : objectContents_.takeMoves())
    {
        session_->moveTaskInventory(move.region, move.localId, move.item, move.folder);
    }
}

} // namespace viewer
