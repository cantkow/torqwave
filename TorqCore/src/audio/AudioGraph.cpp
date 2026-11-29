#include "tq/AudioGraph.h"

#include <algorithm>
#include <map>
#include <queue>

namespace tq
{
namespace
{
    class PassthroughIoProcessor final : public AudioProcessor
    {
    public:
        PassthroughIoProcessor (std::string label, int ch) : name (std::move (label)), channels (ch) {}
        std::string getName() const override { return name; }
        void prepareToPlay (double, int) override {}
        void processBlock (AudioBuffer<float>&, MidiBuffer&) override {}
        int getNumInputChannels() const noexcept override  { return channels; }
        int getNumOutputChannels() const noexcept override { return channels; }

    private:
        std::string name;
        int channels = 2;
    };
}

AudioGraph::AudioGraph() = default;

AudioGraph::NodeId AudioGraph::addNode (std::unique_ptr<AudioProcessor> proc)
{
    if (! proc) return 0;
    const NodeId id = nextId++;
    if (prepared)
        proc->prepareToPlay (currentRate, currentBlockSize);
    nodes.push_back ({ id, std::move (proc), false, false, false });
    rebuild();
    return id;
}

AudioGraph::NodeId AudioGraph::addAudioInputNode (int numChannels)
{
    const NodeId id = nextId++;
    nodes.push_back ({ id, std::make_unique<PassthroughIoProcessor> ("Audio In", numChannels), false, true, false });
    rebuild();
    return id;
}

AudioGraph::NodeId AudioGraph::addAudioOutputNode (int numChannels)
{
    const NodeId id = nextId++;
    nodes.push_back ({ id, std::make_unique<PassthroughIoProcessor> ("Audio Out", numChannels), false, false, true });
    rebuild();
    return id;
}

bool AudioGraph::removeNode (NodeId id)
{
    const auto it = std::find_if (nodes.begin(), nodes.end(), [id] (const Node& n) { return n.id == id; });
    if (it == nodes.end())
        return false;
    nodes.erase (it);
    connections.erase (std::remove_if (connections.begin(), connections.end(), [id] (const Connection& c) {
        return c.srcNode == id || c.dstNode == id;
    }), connections.end());
    rebuild();
    return true;
}

AudioGraph::Node* AudioGraph::getNode (NodeId id) noexcept
{
    for (auto& n : nodes)
        if (n.id == id)
            return &n;
    return nullptr;
}

bool AudioGraph::addConnection (Connection c)
{
    if (c.srcNode == c.dstNode || ! getNode (c.srcNode) || ! getNode (c.dstNode))
        return false;
    connections.push_back (c);
    rebuild();
    return true;
}

void AudioGraph::clearConnections()
{
    connections.clear();
    rebuild();
}

void AudioGraph::rebuild()
{
    schedule.clear();
    nodeBuffers.resize (nodes.size());
    nodeMidi.resize (nodes.size());

    std::map<NodeId, size_t> idToIdx;
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        idToIdx[nodes[i].id] = i;
        const int ch = max (nodes[i].processor->getNumInputChannels(),
                            nodes[i].processor->getNumOutputChannels());
        nodeBuffers[i].setSize (max (2, ch), max (1, currentBlockSize));
    }

    // Kahn's topological sort
    std::vector<int> inDegree (nodes.size(), 0);
    std::vector<std::vector<size_t>> adj (nodes.size());
    std::vector<std::vector<Connection>> incomingByIdx (nodes.size());

    for (const auto& c : connections)
    {
        const auto sIt = idToIdx.find (c.srcNode);
        const auto dIt = idToIdx.find (c.dstNode);
        if (sIt == idToIdx.end() || dIt == idToIdx.end()) continue;
        const size_t si = sIt->second;
        const size_t di = dIt->second;
        incomingByIdx[di].push_back (c);
        if (std::find (adj[si].begin(), adj[si].end(), di) == adj[si].end())
        {
            adj[si].push_back (di);
            ++inDegree[di];
        }
    }

    std::queue<size_t> q;
    for (size_t i = 0; i < nodes.size(); ++i)
        if (inDegree[i] == 0)
            q.push (i);

    while (! q.empty())
    {
        const size_t u = q.front();
        q.pop();
        schedule.push_back ({ u, std::move (incomingByIdx[u]) });
        for (size_t v : adj[u])
            if (--inDegree[v] == 0)
                q.push (v);
    }

    // Append any remaining nodes (cycle fallback) deterministically
    if (schedule.size() < nodes.size())
    {
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const bool placed = std::any_of (schedule.begin(), schedule.end(), [i] (const RenderStep& rs) { return rs.nodeIndex == i; });
            if (! placed)
                schedule.push_back ({ i, std::move (incomingByIdx[i]) });
        }
    }
}

void AudioGraph::prepareToPlay (double sampleRate, int maxBlockSize)
{
    currentRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    currentBlockSize = max (1, maxBlockSize);
    prepared = true;
    for (auto& n : nodes)
        if (n.processor)
            n.processor->prepareToPlay (currentRate, currentBlockSize);
    rebuild();
}

void AudioGraph::releaseResources()
{
    for (auto& n : nodes)
        if (n.processor)
            n.processor->releaseResources();
    prepared = false;
}

void AudioGraph::processBlock (AudioBuffer<float>& audio, MidiBuffer& midi)
{
    const int numFrames = audio.getNumSamples();
    if (numFrames <= 0)
        return;

    std::map<NodeId, size_t> idToIdx;
    for (size_t i = 0; i < nodes.size(); ++i)
        idToIdx[nodes[i].id] = i;

    for (size_t i = 0; i < nodes.size(); ++i)
    {
        if (nodeBuffers[i].getNumSamples() < numFrames)
            nodeBuffers[i].setSize (nodeBuffers[i].getNumChannels(), numFrames);
        nodeBuffers[i].clear();
        nodeMidi[i].clear();
    }

    bool wroteOutput = false;

    for (const auto& step : schedule)
    {
        auto& node = nodes[step.nodeIndex];
        auto& buf  = nodeBuffers[step.nodeIndex];
        auto& mbuf = nodeMidi[step.nodeIndex];

        if (node.isAudioInput)
        {
            const int ch = min (audio.getNumChannels(), buf.getNumChannels());
            for (int c = 0; c < ch; ++c)
                buf.copyFrom (c, 0, audio.getReadPointer (c), numFrames);
            mbuf.addEvents (midi, 0, numFrames, 0);
            continue;
        }

        // Gather incoming connections
        for (const auto& conn : step.incoming)
        {
            const auto it = idToIdx.find (conn.srcNode);
            if (it == idToIdx.end()) continue;
            const size_t si = it->second;
            if (conn.isMidi)
            {
                mbuf.addEvents (nodeMidi[si], 0, numFrames, 0);
            }
            else if (isPositiveAndBelow (conn.srcChannel, nodeBuffers[si].getNumChannels())
                     && isPositiveAndBelow (conn.dstChannel, buf.getNumChannels()))
            {
                buf.addFrom (conn.dstChannel, 0, nodeBuffers[si].getReadPointer (conn.srcChannel), numFrames);
            }
        }

        if (node.isAudioOutput)
        {
            if (! wroteOutput)
            {
                audio.clear();
                wroteOutput = true;
            }
            const int ch = min (audio.getNumChannels(), buf.getNumChannels());
            for (int c = 0; c < ch; ++c)
                audio.addFrom (c, 0, buf.getReadPointer (c), numFrames);
            continue;
        }

        if (! node.bypassed && node.processor)
        {
            // Wrap exact numFrames view so processors see the block's true sample count
            AudioBuffer<float> blockView (buf.getArrayOfWritePointers(), buf.getNumChannels(), numFrames);
            node.processor->processBlock (blockView, mbuf);
        }
    }
}
}
