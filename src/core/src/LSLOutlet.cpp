#include "blackrock/LSLOutlet.hpp"

namespace blackrock {

LSLOutlet::LSLOutlet(const DeviceInfo& info)
    : info_(info)
{
    lsl::channel_format_t format = info.scaled ? lsl::cf_float32 : lsl::cf_int16;

    lsl::stream_info stream_info(
        info.name,
        info.type,
        info.channel_count,
        info.sample_rate,
        format,
        info.source_id
    );

    lsl::xml_element desc = stream_info.desc();

    // Acquisition metadata
    lsl::xml_element acq = desc.append_child("acquisition");
    acq.append_child_value("manufacturer", "Blackrock Neurotech");
    acq.append_child_value("scaled", info.scaled ? "true" : "false");

    // Channel descriptions
    lsl::xml_element channels = desc.append_child("channels");
    for (int i = 0; i < info.channel_count; ++i) {
        lsl::xml_element ch = channels.append_child("channel");

        // Label
        if (i < static_cast<int>(info.channel_labels.size())) {
            ch.append_child_value("label", info.channel_labels[i]);
        } else {
            ch.append_child_value("label", "Ch" + std::to_string(i + 1));
        }

        // Unit
        if (info.scaled && i < static_cast<int>(info.channel_scaling.size())) {
            ch.append_child_value("unit", info.channel_scaling[i].unit);
        } else if (!info.scaled) {
            ch.append_child_value("unit", "count");
        } else {
            ch.append_child_value("unit", "uV");
        }

        ch.append_child_value("type", info.type);

        // Include scaling metadata in raw mode
        if (!info.scaled && i < static_cast<int>(info.channel_scaling.size())) {
            const auto& sc = info.channel_scaling[i];
            ch.append_child_value("digmin", std::to_string(sc.digmin));
            ch.append_child_value("digmax", std::to_string(sc.digmax));
            ch.append_child_value("anamin", std::to_string(sc.anamin));
            ch.append_child_value("anamax", std::to_string(sc.anamax));
            ch.append_child_value("anaunit", sc.unit);
        }
    }

    outlet_ = std::make_unique<lsl::stream_outlet>(stream_info);
}

LSLOutlet::~LSLOutlet() = default;

void LSLOutlet::pushChunk(const std::vector<float>& data, double timestamp) {
    if (outlet_ && !data.empty()) {
        outlet_->push_chunk_multiplexed(data, timestamp);
    }
}

void LSLOutlet::pushChunk(const std::vector<int16_t>& data, double timestamp) {
    if (outlet_ && !data.empty()) {
        // lsl::stream_outlet::push_chunk_multiplexed accepts int16_t (short)
        outlet_->push_chunk_multiplexed(data, timestamp);
    }
}

std::string LSLOutlet::getStreamName() const {
    return info_.name;
}

bool LSLOutlet::hasConsumers() const {
    return outlet_ && outlet_->have_consumers();
}

} // namespace blackrock
