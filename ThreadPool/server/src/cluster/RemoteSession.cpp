#include "cluster/RemoteSession.h"

namespace arena::cluster {

RemoteSession::RemoteSession(mesh::MeshNode& mesh, std::string ownerNode, uint64_t connId, std::string peer)
    : mesh_(mesh), owner_(std::move(ownerNode)), connId_(connId), peer_(std::move(peer)) {}

bool RemoteSession::send(std::vector<uint8_t> frame) {
    if (closed_.load()) return false;
    return mesh_.send(owner_, mesh::wrapClientFrame(connId_, frame));
}

void RemoteSession::close(const std::string& reason) {
    if (closed_.exchange(true)) return;
    mesh::ClientCloseMsg m;
    m.connId = connId_;
    m.reason = reason;
    mesh_.send(owner_, mesh::meshPack(mesh::MeshType::ClientClose, m));
}

} // namespace arena::cluster
