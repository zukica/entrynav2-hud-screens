// MOST HUDTerminal protocol encoding for MINI F54 / BMW F-series EntryNav2.
// References:
//   - Jiraiya43/EntryNav2-Android-Auto (platform/kombi_most.cpp, channel=0, op=6)
//   - st1ng/nbtevo-carplay-advanced (src/hud.h, src/hudhandles.h, src/hudshapes.h)

#include "f54_most.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace entryevo {
namespace {

const double kPi = 3.14159265358979323846;

struct Vec2 {
  double x;
  double y;
};
using Poly2 = std::vector<Vec2>;

void put16(std::vector<std::uint8_t>* out, std::uint16_t value) {
  out->push_back(static_cast<std::uint8_t>(value >> 8U));
  out->push_back(static_cast<std::uint8_t>(value & 0xffU));
}

std::uint16_t get16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8U) |
                                    p[1]);
}

F54MostCall handle_call(std::uint16_t function, std::uint16_t handle) {
  F54MostCall call;
  call.function = function;
  call.operation = kMostOpStartResultAck;
  put16(&call.data, handle);
  return call;
}

F54MostCall handle_byte_call(std::uint16_t function, std::uint16_t handle,
                             std::uint8_t value) {
  F54MostCall call = handle_call(function, handle);
  call.data.push_back(value);
  return call;
}

std::uint32_t next_utf8_codepoint(const std::string& s, std::size_t* offset) {
  const std::uint8_t b0 = static_cast<std::uint8_t>(s[*offset]);
  if (b0 < 0x80U) {
    ++(*offset);
    return b0;
  }
  if ((b0 & 0xe0U) == 0xc0U && *offset + 1 < s.size()) {
    const std::uint8_t b1 = static_cast<std::uint8_t>(s[*offset + 1]);
    *offset += 2;
    return ((static_cast<std::uint32_t>(b0 & 0x1fU)) << 6U) | (b1 & 0x3fU);
  }
  if ((b0 & 0xf0U) == 0xe0U && *offset + 2 < s.size()) {
    const std::uint8_t b1 = static_cast<std::uint8_t>(s[*offset + 1]);
    const std::uint8_t b2 = static_cast<std::uint8_t>(s[*offset + 2]);
    *offset += 3;
    return ((static_cast<std::uint32_t>(b0 & 0x0fU)) << 12U) |
           ((static_cast<std::uint32_t>(b1 & 0x3fU)) << 6U) | (b2 & 0x3fU);
  }
  if ((b0 & 0xf8U) == 0xf0U && *offset + 3 < s.size()) {
    *offset += 4;
    return ' ';
  }
  ++(*offset);
  return ' ';
}

// ---- Normalized 0..100 vector primitives ----

Poly2 make_shaft(Vec2 a, Vec2 b, double half) {
  const double dx = b.x - a.x;
  const double dy = b.y - a.y;
  const double len = std::sqrt(dx * dx + dy * dy);
  if (len < 1e-3) return {};
  const double nx = -dy / len * half;
  const double ny = dx / len * half;
  return {
      {a.x + nx, a.y + ny},
      {b.x + nx, b.y + ny},
      {b.x - nx, b.y - ny},
      {a.x - nx, a.y - ny},
  };
}

Poly2 make_head(Vec2 base, Vec2 tip, double half) {
  const double dx = tip.x - base.x;
  const double dy = tip.y - base.y;
  const double len = std::sqrt(dx * dx + dy * dy);
  if (len < 1e-3) return {};
  const double nx = -dy / len * half;
  const double ny = dx / len * half;
  return {
      tip,
      {base.x - nx, base.y - ny},
      {base.x + nx, base.y + ny},
  };
}

Poly2 make_joint(Vec2 c, double radius) {
  Poly2 p;
  for (int i = 0; i < 8; ++i) {
    const double a = (22.5 + 45.0 * i) * kPi / 180.0;
    p.push_back({c.x + radius * std::cos(a), c.y + radius * std::sin(a)});
  }
  return p;
}

Poly2 make_ring_arc(Vec2 c, double inner, double outer, double deg0, double deg1) {
  const double a0 = deg0 * kPi / 180.0;
  const double a1 = deg1 * kPi / 180.0;
  return {
      {c.x + outer * std::cos(a0), c.y + outer * std::sin(a0)},
      {c.x + outer * std::cos(a1), c.y + outer * std::sin(a1)},
      {c.x + inner * std::cos(a1), c.y + inner * std::sin(a1)},
      {c.x + inner * std::cos(a0), c.y + inner * std::sin(a0)},
  };
}

void mirror_x(std::vector<Poly2>* polys) {
  for (Poly2& poly : *polys) {
    for (Vec2& pt : poly) {
      pt.x = 100.0 - pt.x;
    }
  }
}

// Build normalized 0..100 maneuver polygons for Android Auto Maneuver.TYPE_*.
std::vector<Poly2> maneuver_polys(std::uint32_t aa_type, bool lht) {
  std::vector<Poly2> out;
  const double s = 8.5;
  const double h = 21.0;

  auto add_straight = [&]() {
    out.push_back(make_shaft({50, 92}, {50, 34}, s));
    out.push_back(make_head({50, 38}, {50, 8}, h));
  };
  auto add_slight_right = [&]() {
    out.push_back(make_shaft({36, 92}, {36, 56}, s));
    out.push_back(make_joint({36, 56}, s));
    out.push_back(make_shaft({36, 56}, {64, 28}, s));
    out.push_back(make_head({60, 32}, {80, 12}, h));
  };
  auto add_turn_right = [&]() {
    out.push_back(make_shaft({32, 92}, {32, 36}, s));
    out.push_back(make_joint({32, 36}, s));
    out.push_back(make_shaft({32, 36}, {66, 36}, s));
    out.push_back(make_head({62, 36}, {90, 36}, h));
  };
  auto add_sharp_right = [&]() {
    out.push_back(make_shaft({32, 92}, {32, 26}, s));
    out.push_back(make_joint({32, 26}, s));
    out.push_back(make_shaft({32, 26}, {66, 60}, s));
    out.push_back(make_head({62, 56}, {82, 76}, h));
  };
  auto add_uturn_right = [&]() {
    out.push_back(make_shaft({30, 92}, {30, 32}, s));
    out.push_back(make_ring_arc({50, 32}, 11.5, 28.5, 180, 225));
    out.push_back(make_ring_arc({50, 32}, 11.5, 28.5, 225, 270));
    out.push_back(make_ring_arc({50, 32}, 11.5, 28.5, 270, 315));
    out.push_back(make_ring_arc({50, 32}, 11.5, 28.5, 315, 360));
    out.push_back(make_shaft({70, 32}, {70, 62}, s));
    out.push_back(make_head({70, 58}, {70, 86}, h));
  };
  auto add_roundabout = [&]() {
    const Vec2 c = {50, 48};
    for (int i = 0; i < 8; ++i) {
      out.push_back(make_ring_arc(c, 16, 28, i * 45.0, (i + 1) * 45.0));
    }
    out.push_back(make_shaft({50, 92}, {50, 72}, s));
    out.push_back(make_head({50, 26}, {50, 4}, 16.0));
  };
  auto add_destination = [&]() {
    out.push_back(make_joint({50, 34}, 18.0));
    out.push_back({{36, 44}, {64, 44}, {50, 88}});
  };

  // Android Auto Maneuver.TYPE_* (exact values produced by rgd_apple_to_aa_type).
  switch (aa_type) {
    case 3:  // AA_KEEP_LEFT
    case 5:  // AA_SLIGHT_LEFT
    case 13: // AA_ON_RAMP_LEFT
    case 21: // AA_OFF_RAMP_LEFT
    case 27: // AA_MERGE_LEFT
      add_slight_right();
      mirror_x(&out);
      break;
    case 4:  // AA_KEEP_RIGHT
    case 6:  // AA_SLIGHT_RIGHT
    case 14: // AA_ON_RAMP_RIGHT
    case 22: // AA_OFF_RAMP_RIGHT
    case 28: // AA_MERGE_RIGHT
      add_slight_right();
      break;
    case 7:  // AA_TURN_LEFT
      add_turn_right();
      mirror_x(&out);
      break;
    case 8:  // AA_TURN_RIGHT
      add_turn_right();
      break;
    case 9:  // AA_SHARP_LEFT
      add_sharp_right();
      mirror_x(&out);
      break;
    case 10: // AA_SHARP_RIGHT
      add_sharp_right();
      break;
    case 11: // AA_UTURN_LEFT
      add_uturn_right();
      mirror_x(&out);
      break;
    case 12: // AA_UTURN_RIGHT
      add_uturn_right();
      break;
    case 30: // AA_ROUNDABOUT_CCW
    case 32: // AA_ROUNDABOUT_CW
    case 43: // AA_ROUNDABOUT_EXIT_CW
    case 45: // AA_ROUNDABOUT_EXIT_CCW
      add_roundabout();
      if (lht) mirror_x(&out);
      break;
    case 39: // AA_DESTINATION
    case 40: // DESTINATION_STRAIGHT
    case 41: // AA_DESTINATION_LEFT
    case 42: // AA_DESTINATION_RIGHT
      add_destination();
      break;
    default: // AA_STRAIGHT (36), AA_DEPART (1), AA_FERRY (37), etc.
      add_straight();
      break;
  }
  return out;
}

int normalize_angle(int angle) {
  while (angle > 180) angle -= 360;
  while (angle < -180) angle += 360;
  return angle;
}

// Build normalized 0..100 polygons for a single lane arrow direction.
std::vector<Poly2> lane_arrow_polys(int angle_deg, bool lht) {
  const int a = normalize_angle(angle_deg);
  const int abs_a = a < 0 ? -a : a;
  std::vector<Poly2> out;
  const double s = 9.0;
  const double h = 23.0;

  if (abs_a <= 20) {
    // Straight
    out.push_back(make_shaft({50, 92}, {50, 36}, s));
    out.push_back(make_head({50, 40}, {50, 8}, h));
  } else if (abs_a <= 59) {
    // Slight turn
    out.push_back(make_shaft({38, 92}, {38, 56}, s));
    out.push_back(make_shaft({38, 56}, {64, 30}, s));
    out.push_back(make_head({58, 36}, {82, 12}, h));
    if (a < 0) mirror_x(&out);
  } else if (abs_a <= 159) {
    // Normal turn
    out.push_back(make_shaft({34, 92}, {34, 38}, s));
    out.push_back(make_shaft({34, 38}, {66, 38}, s));
    out.push_back(make_head({60, 38}, {90, 38}, h));
    if (a < 0) mirror_x(&out);
  } else {
    // U-turn
    out.push_back(make_shaft({30, 92}, {30, 34}, s));
    out.push_back(make_shaft({30, 34}, {70, 34}, s));
    out.push_back(make_shaft({70, 34}, {70, 62}, s));
    out.push_back(make_head({70, 56}, {70, 88}, h));
    const bool left_uturn = (a < 0) || (a == 180 && !lht);
    if (left_uturn) mirror_x(&out);
  }
  return out;
}

std::vector<F54Point> map_poly_to_box(const Poly2& poly,
                                      const F54PictureBox& box) {
  std::vector<F54Point> pts;
  pts.reserve(poly.size());
  const double w = static_cast<double>(box.x1 > box.x0 ? box.x1 - box.x0 : 1);
  const double h = static_cast<double>(box.y1 > box.y0 ? box.y1 - box.y0 : 1);
  for (const Vec2& v : poly) {
    const double cx = std::max(0.0, std::min(100.0, v.x));
    const double cy = std::max(0.0, std::min(100.0, v.y));
    F54Point p;
    p.x = static_cast<std::uint16_t>(std::lround(box.x0 + cx * w / 100.0));
    p.y = static_cast<std::uint16_t>(std::lround(box.y0 + cy * h / 100.0));
    pts.push_back(p);
  }
  return pts;
}

void emit_polys(std::uint16_t target_buffer, const std::vector<Poly2>& polys,
                const F54PictureBox& box, std::vector<F54MostCall>* out) {
  for (const Poly2& poly : polys) {
    if (poly.size() < 3) continue;
    out->push_back(f54_polygon_call(target_buffer, map_poly_to_box(poly, box)));
  }
}

}  // namespace

void F54HandleLearner::reset() {
  handles_ = F54HandleMap();
  pics_ = 0;
  have_frame_ = false;
  done_ = false;
  text_first_ = false;
}

void F54HandleLearner::on_create_instance(const std::uint8_t* data,
                                          std::size_t size) {
  if (data != nullptr && size >= 4 && get16(data) == 1) {
    reset();
  }
}

bool F54HandleLearner::on_frame_add_item(const std::uint8_t* data,
                                         std::size_t size) {
  if (data == nullptr || size < 7) return false;
  const std::uint16_t frame = get16(data);
  const std::uint16_t item = get16(data + 2);
  const std::uint16_t kind = get16(data + 5);
  if (frame == 0 || item == 0) return false;
  if (!have_frame_) {
    handles_.frame = frame;
    have_frame_ = true;
  }
  if (frame != handles_.frame) return false;

  switch (kind) {
    case 4: {
      const std::uint8_t first_pic = text_first_ ? 4 : 0;
      if (pics_ == first_pic) {
        handles_.picture_a = item;
      } else if (pics_ == first_pic + 1) {
        handles_.picture_b = item;
      }
      if (pics_ < 255) ++pics_;
      break;
    }
    case 3:
      if (pics_ == 0) text_first_ = true;
      if (handles_.street == 0) handles_.street = item;
      break;
    case 5:
      if (pics_ == 0) text_first_ = true;
      if (handles_.distance == 0) handles_.distance = item;
      break;
    case 2:
      if (pics_ == 0) text_first_ = true;
      if (handles_.unit == 0) handles_.unit = item;
      break;
    case 6:
      if (handles_.bar == 0) handles_.bar = item;
      break;
    default:
      break;
  }

  if (!done_ && handles_.complete()) {
    done_ = true;
    return true;
  }
  return false;
}

F54HandleMap f54_default_handles() {
  F54HandleMap m;
  m.frame = 1;
  m.street = 2;
  m.distance = 3;
  m.unit = 4;
  m.picture_a = 5;
  m.picture_b = 6;
  m.bar = 0;
  return m;
}

F54PictureBox f54_default_picture_box() {
  // Car-verified MINI F54 120x72 picture box (nbtevo-carplay-advanced/src/hud.h).
  return F54PictureBox(35, 15, 85, 65);
}

F54PictureBox f54_fit_picture_box(std::uint16_t width, std::uint16_t height) {
  if (width == 0 || height == 0) {
    return f54_default_picture_box();
  }
  if (width <= 140 && height <= 90) {
    return F54PictureBox(35, 15, 85, 65);
  }
  if (width >= 170 && height >= 120) {
    return F54PictureBox(70, 20, 170, 120);
  }
  const std::uint16_t side =
      static_cast<std::uint16_t>(std::min(width, height) * 70 / 100);
  const std::uint16_t x0 = static_cast<std::uint16_t>((width - side) / 2);
  const std::uint16_t y0 = static_cast<std::uint16_t>((height - side) / 2);
  return F54PictureBox(x0, y0, static_cast<std::uint16_t>(x0 + side),
                       static_cast<std::uint16_t>(y0 + side));
}

VmostMessage f54_registry_request() {
  VmostMessage message;
  message.address = kRegistryAddress;
  message.fblock = kRegistryFblock;
  message.instance = 0;
  message.function = kRegistryFkt;
  message.operation = kMostOpGet;
  message.channel = kMostControlChannel;
  message.data.assign(4, 0);
  return message;
}

bool f54_registry_find_fblock(const std::uint8_t* data, std::size_t size,
                              std::uint8_t fblock, std::uint8_t instance,
                              std::uint16_t* host) {
  if (data == nullptr || host == nullptr || size < 4) return false;
  // Standard MOST Registry 0x0a01 Status payload is packed 4-byte tuples:
  // [addr_hi, addr_lo, fblock, instance]. Some stacks prepend a 2-byte header.
  const std::size_t start = (size % 4 == 2) ? 2 : 0;
  for (std::size_t i = start; i + 4 <= size; i += 4) {
    if (data[i + 2] == fblock && data[i + 3] == instance) {
      const std::uint16_t addr = get16(data + i);
      if (addr != 0) {
        *host = addr;
        return true;
      }
    }
  }
  return false;
}

bool f54_registry_find_hud(const std::uint8_t* data, std::size_t size,
                           std::uint16_t* host) {
  return f54_registry_find_fblock(data, size, kHudFblock, kHudInstanceHud,
                                  host);
}

F54MostCall f54_image_get_size_call(std::uint16_t handle, bool with_flag) {
  F54MostCall call = handle_call(kHudImageGetSize, handle);
  if (with_flag) {
    call.data.push_back(1);
  }
  return call;
}

bool f54_parse_image_size(const std::uint8_t* data, std::size_t size,
                          F54ImageSize* out) {
  if (data == nullptr || out == nullptr) return false;
  if (size == 6) {
    out->handle = get16(data);
    out->width = get16(data + 2);
    out->height = get16(data + 4);
    return out->handle != 0 && out->width > 0 && out->height > 0;
  }
  if (size == 7) {
    out->handle = get16(data);
    out->width = get16(data + 3);
    out->height = get16(data + 5);
    return out->handle != 0 && out->width > 0 && out->height > 0;
  }
  return false;
}

F54MostCall f54_show_call(std::uint16_t handle, bool visible) {
  return handle_byte_call(kHudSetVisibility, handle, visible ? 1 : 0);
}

F54MostCall f54_swap_call(std::uint16_t hide, std::uint16_t show) {
  F54MostCall call = handle_call(kHudSwitchVisibility, hide);
  put16(&call.data, show);
  return call;
}

F54MostCall f54_text_call(std::uint16_t handle, const std::string& utf8) {
  F54MostCall call = handle_byte_call(kHudSetText, handle, 0);
  std::size_t offset = 0;
  std::size_t chars = 0;
  while (offset < utf8.size() && chars < 32) {
    const std::uint32_t cp = next_utf8_codepoint(utf8, &offset);
    const std::uint16_t u16 =
        (cp >= 0x20U && cp <= 0xffffU && cp != 0x7fU)
            ? static_cast<std::uint16_t>(cp)
            : static_cast<std::uint16_t>(' ');
    put16(&call.data, u16);
    ++chars;
  }
  put16(&call.data, 0);  // UTF-16BE NUL terminator
  return call;
}

F54MostCall f54_empty_call(std::uint16_t handle) {
  return handle_call(kHudRemoveAll, handle);
}

F54MostCall f54_line_call(std::uint16_t handle, std::uint8_t width) {
  return handle_byte_call(kHudSetLineWidth, handle, width);
}

F54MostCall f54_fill_call(std::uint16_t handle, std::uint8_t colour) {
  return handle_byte_call(kHudSetFillColor, handle, colour);
}

F54MostCall f54_polygon_call(std::uint16_t handle,
                             const std::vector<F54Point>& points) {
  F54MostCall call = handle_call(kHudAddPolygon, handle);
  put16(&call.data, 0);
  call.data.push_back(3);  // filled polygon mode
  call.data.push_back(static_cast<std::uint8_t>(points.size()));
  for (const F54Point& pt : points) {
    put16(&call.data, pt.x);
    put16(&call.data, pt.y);
  }
  return call;
}

std::string f54_unit_label(std::uint32_t display_distance_unit) {
  switch (display_distance_unit) {
    case 1: return "m";
    case 2: return "km";
    case 3: return "km";
    case 4: return "mi";
    case 5: return "mi";
    case 6: return "ft";
    case 7: return "yd";
    default: return "";
  }
}

bool f54_parse_lanes(const std::string& encoded, std::vector<F54Lane>* out) {
  if (out == nullptr) return false;
  out->clear();
  if (encoded.empty()) return false;

  std::size_t pos = 0;
  while (pos < encoded.size() && out->size() < 6) {
    std::size_t end = encoded.find(';', pos);
    if (end == std::string::npos) end = encoded.size();
    const std::string item = encoded.substr(pos, end - pos);
    pos = end + 1;
    if (item.empty()) continue;

    const std::size_t slash1 = item.find('/');
    if (slash1 == std::string::npos) continue;
    const std::size_t slash2 = item.find('/', slash1 + 1);
    if (slash2 == std::string::npos) continue;

    F54Lane lane;
    lane.status = static_cast<std::uint8_t>(
        std::strtol(item.substr(0, slash1).c_str(), nullptr, 10));
    lane.highlight = static_cast<int>(
        std::strtol(item.substr(slash1 + 1, slash2 - slash1 - 1).c_str(),
                    nullptr, 10));
    const std::string angs = item.substr(slash2 + 1);
    std::size_t apos = 0;
    while (apos < angs.size() && lane.angles.size() < 4) {
      std::size_t aend = angs.find(',', apos);
      if (aend == std::string::npos) aend = angs.size();
      if (aend > apos) {
        lane.angles.push_back(static_cast<int>(
            std::strtol(angs.substr(apos, aend - apos).c_str(), nullptr, 10)));
      }
      apos = aend + 1;
    }
    if (lane.angles.empty() && lane.highlight != 1000) {
      lane.angles.push_back(lane.highlight);
    }
    if (!lane.angles.empty()) {
      out->push_back(lane);
    }
  }
  return !out->empty();
}

int f54_approach_level(const GuidanceUpdate& guidance) {
  // AA_DEPART (1) is a start marker, not an upcoming turn.
  if (guidance.maneuver_type == 1) return 0;
  // Match OEM MINI F54 HUD countdown zone (~500m, or shorter if the step is
  // shorter, down to 50m). At 300m in a 500m zone this yields level 7 (~70%),
  // closely matching the factory HUD capsule bar.
  const std::uint32_t zone =
      (guidance.step_length_m >= 50U && guidance.step_length_m < 500U)
          ? guidance.step_length_m
          : 500U;
  if (guidance.distance_m >= zone) return 0;
  const std::uint32_t remaining_pct = (guidance.distance_m * 10U) / zone;
  const std::uint32_t level = remaining_pct + 1U;
  return level > 10U ? 10 : static_cast<int>(level);
}

namespace {

std::vector<int> parse_angle_list(const std::string& csv) {
  std::vector<int> out;
  std::size_t pos = 0;
  while (pos < csv.size() && out.size() < 8) {
    std::size_t end = csv.find(',', pos);
    if (end == std::string::npos) end = csv.size();
    if (end > pos) {
      out.push_back(normalize_angle(static_cast<int>(
          std::strtol(csv.substr(pos, end - pos).c_str(), nullptr, 10))));
    }
    pos = end + 1;
  }
  return out;
}

// Convert CarPlay navigation heading angle (0 = straight/up, +90 = right,
// -90 = left, 180 = down) to unit screen vector (x right, y down).
Vec2 nav_dir(int angle_deg) {
  const double rad = static_cast<double>(angle_deg) * kPi / 180.0;
  return {std::sin(rad), -std::cos(rad)};
}

// Fallback exit heading when CarPlay does not provide an explicit exit_angle.
bool default_exit_angle(std::uint32_t aa_type, int* out_angle) {
  switch (aa_type) {
    case 3:   // AA_KEEP_LEFT
    case 5:   // AA_SLIGHT_LEFT
    case 13:  // AA_ON_RAMP_LEFT
    case 21:  // AA_OFF_RAMP_LEFT
    case 27:  // AA_MERGE_LEFT
      *out_angle = -45;
      return true;
    case 4:   // AA_KEEP_RIGHT
    case 6:   // AA_SLIGHT_RIGHT
    case 14:  // AA_ON_RAMP_RIGHT
    case 22:  // AA_OFF_RAMP_RIGHT
    case 28:  // AA_MERGE_RIGHT
      *out_angle = 45;
      return true;
    case 7:  // AA_TURN_LEFT
      *out_angle = -90;
      return true;
    case 8:  // AA_TURN_RIGHT
      *out_angle = 90;
      return true;
    case 9:  // AA_SHARP_LEFT
      *out_angle = -135;
      return true;
    case 10:  // AA_SHARP_RIGHT
      *out_angle = 135;
      return true;
    case 36:  // AA_STRAIGHT
    case 1:   // AA_DEPART
    case 37:  // AA_FERRY
      *out_angle = 0;
      return true;
    default:
      return false;
  }
}

// Build 3-layer OEM MINI F54 junction overview polygons in 0..100 space:
//   - casing_out (color 5: OEM day-green / night-orange): outer road border
//   - fill_out   (color 3: dark grey): inner road asphalt surface
//   - main_out   (color 4: bright white): active route line + crisp arrowhead
// Matches the factory MINI F54 HUD map-slice aesthetic.
bool build_junction_overview(const GuidanceUpdate& g,
                             std::vector<Poly2>* casing_out,
                             std::vector<Poly2>* fill_out,
                             std::vector<Poly2>* main_out) {
  const bool is_roundabout =
      (g.junction_type == 1) || g.maneuver_type == 30 ||
      g.maneuver_type == 32 || g.maneuver_type == 43 ||
      g.maneuver_type == 45;
  const std::vector<int> angles = parse_angle_list(g.junction_angles);
  const bool has_exit = (g.exit_angle >= -180 && g.exit_angle <= 180);

  if (is_roundabout) {
    const Vec2 c = {50.0, 46.0};
    const int exit_a = has_exit ? normalize_angle(g.exit_angle) : 0;
    const std::vector<int> stubs =
        angles.empty() ? std::vector<int>{-90, 0, 90} : angles;

    // Layer 1 (casing, color 5) + Layer 2 (asphalt fill, color 3): ring + stems.
    for (int i = 0; i < 8; ++i) {
      casing_out->push_back(
          make_ring_arc(c, 13.5, 29.5, i * 45.0, (i + 1) * 45.0));
      fill_out->push_back(
          make_ring_arc(c, 17.0, 26.0, i * 45.0, (i + 1) * 45.0));
    }
    casing_out->push_back(make_shaft({50.0, 94.0}, {50.0, 71.0}, 11.5));
    fill_out->push_back(make_shaft({50.0, 94.0}, {50.0, 71.0}, 8.0));

    for (int a : stubs) {
      const int na = normalize_angle(a);
      if (std::abs(na) >= 165) continue;
      const Vec2 d = nav_dir(na);
      const bool is_ex = (std::abs(normalize_angle(na - exit_a)) <= 12);
      const double cw = is_ex ? 11.0 : 9.0;
      const double fw = is_ex ? 7.5 : 5.5;
      const Vec2 p0 = {c.x + d.x * 23.0, c.y + d.y * 23.0};
      const Vec2 p1 = {c.x + d.x * 46.0, c.y + d.y * 46.0};
      casing_out->push_back(make_shaft(p0, p1, cw));
      fill_out->push_back(make_shaft(p0, p1, fw));
    }
    // Ensure active exit road exists even if angles[] omitted it.
    {
      const Vec2 ed = nav_dir(exit_a);
      const Vec2 p0 = {c.x + ed.x * 23.0, c.y + ed.y * 23.0};
      const Vec2 p1 = {c.x + ed.x * 46.0, c.y + ed.y * 46.0};
      casing_out->push_back(make_shaft(p0, p1, 11.0));
      fill_out->push_back(make_shaft(p0, p1, 7.5));
    }

    // Layer 3 (bright white route arrow, color 4).
    main_out->push_back(make_shaft({50.0, 92.0}, {50.0, 69.0}, 4.5));
    double screen_exit = static_cast<double>(exit_a) - 90.0;
    while (screen_exit < 0.0) screen_exit += 360.0;
    while (screen_exit >= 360.0) screen_exit -= 360.0;
    const bool cw_dir = g.left_hand_traffic;
    double sweep = cw_dir ? (screen_exit - 90.0) : (90.0 - screen_exit);
    while (sweep <= 0.0) sweep += 360.0;
    const int segs =
        std::max(1, std::min(6, static_cast<int>(sweep / 45.0) + 1));
    for (int i = 0; i < segs; ++i) {
      const double a0 = cw_dir ? (90.0 + sweep * i / segs)
                               : (90.0 - sweep * (i + 1) / segs);
      const double a1 = cw_dir ? (90.0 + sweep * (i + 1) / segs)
                               : (90.0 - sweep * i / segs);
      main_out->push_back(make_ring_arc(c, 19.0, 24.0, a0, a1));
    }
    const Vec2 ed = nav_dir(exit_a);
    const Vec2 p0 = {c.x + ed.x * 22.0, c.y + ed.y * 22.0};
    const Vec2 p1 = {c.x + ed.x * 34.0, c.y + ed.y * 34.0};
    const Vec2 tip = {c.x + ed.x * 48.0, c.y + ed.y * 48.0};
    main_out->push_back(make_shaft(p0, p1, 4.5));
    main_out->push_back(make_head(p1, tip, 11.5));
    return true;
  }

  // U-turn and destination keep their dedicated icon shapes.
  if (g.maneuver_type == 11 || g.maneuver_type == 12 ||
      (g.maneuver_type >= 39 && g.maneuver_type <= 42)) {
    return false;
  }

  int exit_a = 0;
  bool have_route = false;
  if (has_exit && std::abs(normalize_angle(g.exit_angle)) < 165) {
    exit_a = normalize_angle(g.exit_angle);
    have_route = true;
  } else if (default_exit_angle(g.maneuver_type, &exit_a)) {
    have_route = true;
  }
  if (!have_route && angles.empty()) return false;

  // Shift junction center opposite to the turn direction (matching OEM photo:
  // vertical stem on the left when turning right, on the right when turning left).
  double cx = 50.0;
  if (have_route && exit_a > 20) cx = 36.0;
  else if (have_route && exit_a < -20) cx = 64.0;
  const Vec2 c = {cx, 52.0};

  // Layer 1 (casing, color 5) + Layer 2 (dark grey asphalt, color 3).
  casing_out->push_back(make_shaft({c.x, 96.0}, c, 12.0));
  casing_out->push_back(make_joint(c, 12.0));
  fill_out->push_back(make_shaft({c.x, 96.0}, c, 8.2));
  fill_out->push_back(make_joint(c, 8.2));

  // Side roads from CarPlay junction_angles (if present).
  for (int a : angles) {
    const int na = normalize_angle(a);
    if (std::abs(na) >= 165) continue;
    if (have_route && std::abs(normalize_angle(na - exit_a)) <= 12) continue;
    const Vec2 d = nav_dir(na);
    const Vec2 end_pt = {c.x + d.x * 46.0, c.y + d.y * 46.0};
    casing_out->push_back(make_shaft(c, end_pt, 10.5));
    fill_out->push_back(make_shaft(c, end_pt, 6.8));
  }

  // Active exit road casing + asphalt.
  if (have_route) {
    const Vec2 d = nav_dir(exit_a);
    const Vec2 road_end = {c.x + d.x * 52.0, c.y + d.y * 52.0};
    casing_out->push_back(make_shaft(c, road_end, 12.0));
    fill_out->push_back(make_shaft(c, road_end, 8.2));

    // Layer 3 (bright white route arrow, color 4): stem + pivot + exit arrow.
    main_out->push_back(make_shaft({c.x, 94.0}, c, 4.5));
    main_out->push_back(make_joint(c, 4.8));
    const Vec2 p1 = {c.x + d.x * 26.0, c.y + d.y * 26.0};
    const Vec2 tip = {c.x + d.x * 42.0, c.y + d.y * 42.0};
    main_out->push_back(make_shaft(c, p1, 4.5));
    main_out->push_back(make_head(p1, tip, 11.5));
  } else {
    *main_out = maneuver_polys(g.maneuver_type, g.left_hand_traffic);
  }
  return true;
}

// Emit an OEM-style vertical capsule approach countdown bar (thin light-grey
// rounded pill outline + bright solid inner bar anchored at the top, draining
// smoothly from 10 down to 1 as remaining distance decreases to 0m).
void emit_approach_bar(std::uint16_t target_buffer, int level,
                       const F54PictureBox& bar_box,
                       std::vector<F54MostCall>* out) {
  if (level <= 0) return;
  const int clamped = level > 10 ? 10 : level;
  const std::uint16_t x0 = bar_box.x0;
  const std::uint16_t x1 = bar_box.x1;
  const std::uint16_t y0 = bar_box.y0;
  const std::uint16_t y1 = bar_box.y1;
  if (x1 <= x0 + 4 || y1 <= y0 + 6) return;

  auto make_pt = [](std::uint16_t px, std::uint16_t py) {
    F54Point pt;
    pt.x = px;
    pt.y = py;
    return pt;
  };
  auto rect_poly = [&](std::uint16_t rx0, std::uint16_t ry0,
                       std::uint16_t rx1, std::uint16_t ry1) {
    std::vector<F54Point> pts;
    pts.push_back(make_pt(rx0, ry0));
    pts.push_back(make_pt(rx1, ry0));
    pts.push_back(make_pt(rx1, ry1));
    pts.push_back(make_pt(rx0, ry1));
    return pts;
  };

  // Thin capsule frame (4 perimeter strips with 1px chamfered corners).
  out->push_back(f54_fill_call(target_buffer, kHudColorDim));
  // Left & right vertical walls.
  out->push_back(f54_polygon_call(
      target_buffer, rect_poly(x0, static_cast<std::uint16_t>(y0 + 1),
                               static_cast<std::uint16_t>(x0 + 1),
                               static_cast<std::uint16_t>(y1 - 1))));
  out->push_back(f54_polygon_call(
      target_buffer, rect_poly(static_cast<std::uint16_t>(x1 - 1),
                               static_cast<std::uint16_t>(y0 + 1), x1,
                               static_cast<std::uint16_t>(y1 - 1))));
  // Top & bottom rounded caps.
  out->push_back(f54_polygon_call(
      target_buffer, rect_poly(static_cast<std::uint16_t>(x0 + 1), y0,
                               static_cast<std::uint16_t>(x1 - 1),
                               static_cast<std::uint16_t>(y0 + 1))));
  out->push_back(f54_polygon_call(
      target_buffer, rect_poly(static_cast<std::uint16_t>(x0 + 1),
                               static_cast<std::uint16_t>(y1 - 1),
                               static_cast<std::uint16_t>(x1 - 1), y1)));

  // Inner solid countdown pillar anchored at the top (matching OEM HUD photo),
  // with 2px breathing gap inside the capsule outline.
  const std::uint16_t ix0 = static_cast<std::uint16_t>(x0 + 2);
  const std::uint16_t ix1 = static_cast<std::uint16_t>(x1 - 2);
  const std::uint16_t iy0 = static_cast<std::uint16_t>(y0 + 2);
  const std::uint16_t iy1_max = static_cast<std::uint16_t>(y1 - 2);
  if (ix1 <= ix0 || iy1_max <= iy0 + 2) return;

  const std::uint16_t inner_h = static_cast<std::uint16_t>(iy1_max - iy0);
  const std::uint16_t fill_h = static_cast<std::uint16_t>(
      std::max<int>(3, (static_cast<int>(inner_h) * clamped) / 10));
  const std::uint16_t iy1 = static_cast<std::uint16_t>(
      std::min<int>(iy1_max, iy0 + fill_h));

  out->push_back(f54_fill_call(target_buffer, kHudColorMain));
  out->push_back(f54_polygon_call(target_buffer, rect_poly(ix0, iy0, ix1, iy1)));
}

}  // namespace

std::vector<F54MostCall> f54_draw_picture_calls(const F54DisplayFrame& frame,
                                                std::uint16_t target_buffer,
                                                std::uint16_t canvas_width,
                                                std::uint16_t canvas_height) {
  std::vector<F54MostCall> out;
  if (target_buffer == 0) return out;

  const F54PictureBox box =
      (frame.picture_box.x1 > frame.picture_box.x0 &&
       frame.picture_box.y1 > frame.picture_box.y0)
          ? frame.picture_box
          : f54_default_picture_box();

  out.push_back(f54_empty_call(target_buffer));
  out.push_back(f54_line_call(target_buffer, 0));

  std::vector<F54Lane> lanes;
  const bool has_lanes = f54_parse_lanes(frame.guidance.lanes, &lanes);
  const int approach = f54_approach_level(frame.guidance);

  // Layout matching OEM MINI F54 HUD:
  //   - Left: vertical capsule countdown bar (when inside approach zone)
  //   - Center-right / top: 3-layer OEM green-bordered junction overview
  //   - Bottom strip (when CarPlay provides lanes): multi-lane guidance arrows
  F54PictureBox arrow_box = box;
  if (has_lanes) {
    const std::uint16_t box_h = static_cast<std::uint16_t>(box.y1 - box.y0);
    const std::uint16_t top_h = static_cast<std::uint16_t>(box_h * 60 / 100);
    const std::uint16_t top_w = top_h;
    const std::uint16_t mid_x = static_cast<std::uint16_t>(
        (box.x0 + box.x1) / 2 + (approach > 0 ? 4 : 0));
    const std::uint16_t top_y0 =
        box.y0 >= 4 ? static_cast<std::uint16_t>(box.y0 - 3) : box.y0;
    arrow_box = F54PictureBox(
        mid_x > top_w / 2 ? static_cast<std::uint16_t>(mid_x - top_w / 2)
                          : box.x0,
        top_y0, static_cast<std::uint16_t>(mid_x + top_w / 2),
        static_cast<std::uint16_t>(top_y0 + top_h));
  } else if (approach > 0 && canvas_width >= 100) {
    // Shift junction overview slightly right to leave clean room for the left
    // OEM capsule bar, matching the factory HUD composition.
    const std::uint16_t shift = 5;
    if (box.x1 + shift < canvas_width - 4) {
      arrow_box = F54PictureBox(static_cast<std::uint16_t>(box.x0 + shift),
                                box.y0,
                                static_cast<std::uint16_t>(box.x1 + shift),
                                box.y1);
    }
  }

  // Build 3-layer OEM junction overview polygons.
  std::vector<Poly2> junc_casing;
  std::vector<Poly2> junc_fill;
  std::vector<Poly2> junc_main;
  if (!build_junction_overview(frame.guidance, &junc_casing, &junc_fill,
                               &junc_main)) {
    junc_main = maneuver_polys(frame.guidance.maneuver_type,
                               frame.guidance.left_hand_traffic);
  }

  // Pass 1 (OEM accent color index 5: day=green, night=amber-orange):
  // Road outer casing for the junction overview.
  if (!junc_casing.empty()) {
    out.push_back(f54_fill_call(target_buffer, kHudColorAccent));
    emit_polys(target_buffer, junc_casing, arrow_box, &out);
  }

  // Pass 2 (dim grey index 3): road asphalt interior + inactive lane arrows.
  bool emitted_dim = false;
  if (!junc_fill.empty()) {
    out.push_back(f54_fill_call(target_buffer, kHudColorDim));
    emitted_dim = true;
    emit_polys(target_buffer, junc_fill, arrow_box, &out);
  }

  std::uint16_t lane_y0 = 0;
  std::uint16_t lane_y1 = 0;
  std::uint16_t cell_w = 0;
  std::uint16_t start_x = 0;
  if (has_lanes) {
    lane_y0 = static_cast<std::uint16_t>(arrow_box.y1 + 3);
    lane_y1 =
        (canvas_height > box.y1 + 2)
            ? static_cast<std::uint16_t>(
                  std::min<int>(canvas_height - 2, box.y1 + 4))
            : box.y1;
    const std::uint16_t strip_margin =
        canvas_width >= 100 ? static_cast<std::uint16_t>(canvas_width / 10) : 4;
    const std::uint16_t strip_x0 =
        std::min<std::uint16_t>(box.x0, strip_margin);
    const std::uint16_t strip_x1 =
        canvas_width > strip_margin
            ? std::max<std::uint16_t>(
                  box.x1, static_cast<std::uint16_t>(canvas_width - strip_margin))
            : box.x1;
    const std::size_t n = lanes.size();
    const std::uint16_t strip_w =
        static_cast<std::uint16_t>(strip_x1 > strip_x0 ? strip_x1 - strip_x0 : 1);
    const std::uint16_t lane_h =
        static_cast<std::uint16_t>(lane_y1 > lane_y0 ? lane_y1 - lane_y0 : 1);
    cell_w = static_cast<std::uint16_t>(
        std::min<std::uint16_t>(static_cast<std::uint16_t>(strip_w / n),
                                static_cast<std::uint16_t>(lane_h + 4)));
    const std::uint16_t total_w = static_cast<std::uint16_t>(cell_w * n);
    start_x = static_cast<std::uint16_t>(strip_x0 + (strip_w - total_w) / 2);

    for (std::size_t i = 0; i < n; ++i) {
      const F54Lane& lane = lanes[i];
      const F54PictureBox cell(
          static_cast<std::uint16_t>(start_x + i * cell_w + 1), lane_y0,
          static_cast<std::uint16_t>(start_x + (i + 1) * cell_w - 1), lane_y1);
      const bool active = (lane.status > 0) || (lane.highlight != 1000);
      for (int ang : lane.angles) {
        const bool is_hl =
            active && (lane.highlight == 1000 ||
                       normalize_angle(ang) == normalize_angle(lane.highlight));
        if (!is_hl) {
          if (!emitted_dim) {
            out.push_back(f54_fill_call(target_buffer, kHudColorDim));
            emitted_dim = true;
          }
          emit_polys(target_buffer,
                     lane_arrow_polys(ang, frame.guidance.left_hand_traffic),
                     cell, &out);
        }
      }
    }
  }

  // Pass 3 (bright white index 4): active route arrow + highlighted lanes.
  out.push_back(f54_fill_call(target_buffer, kHudColorMain));
  emit_polys(target_buffer, junc_main, arrow_box, &out);
  if (has_lanes) {
    for (std::size_t i = 0; i < lanes.size(); ++i) {
      const F54Lane& lane = lanes[i];
      const bool active = (lane.status > 0) || (lane.highlight != 1000);
      if (!active) continue;
      const F54PictureBox cell(
          static_cast<std::uint16_t>(start_x + i * cell_w + 1), lane_y0,
          static_cast<std::uint16_t>(start_x + (i + 1) * cell_w - 1), lane_y1);
      if (lane.highlight != 1000) {
        emit_polys(target_buffer,
                   lane_arrow_polys(lane.highlight,
                                    frame.guidance.left_hand_traffic),
                   cell, &out);
      } else {
        for (int ang : lane.angles) {
          emit_polys(target_buffer,
                     lane_arrow_polys(ang, frame.guidance.left_hand_traffic),
                     cell, &out);
        }
      }
    }
  }

  // Pass 4: OEM vertical capsule countdown bar on the left side.
  if (approach > 0) {
    const std::uint16_t bar_w = canvas_width >= 100 ? 7 : 5;
    const std::uint16_t bar_x0 =
        canvas_width >= 100 ? 18 : static_cast<std::uint16_t>(
                                       arrow_box.x0 > bar_w + 4
                                           ? arrow_box.x0 - bar_w - 4
                                           : 2);
    const std::uint16_t bar_x1 = static_cast<std::uint16_t>(bar_x0 + bar_w);
    const std::uint16_t bar_y0 = static_cast<std::uint16_t>(arrow_box.y0 + 2);
    const std::uint16_t bar_y1 = static_cast<std::uint16_t>(arrow_box.y1 - 2);
    emit_approach_bar(target_buffer, approach,
                      F54PictureBox(bar_x0, bar_y0, bar_x1, bar_y1), &out);
  }
  return out;
}

std::vector<F54MostCall> f54_draw_frame_calls(
    const F54DisplayFrame& frame, std::uint16_t visible_buffer,
    std::uint16_t* next_visible_buffer, std::uint16_t canvas_width,
    std::uint16_t canvas_height) {
  std::vector<F54MostCall> out;
  const F54HandleMap& h = frame.handles;
  if (h.frame == 0 || h.picture_a == 0) return out;

  std::uint16_t target = h.picture_a;
  if (h.picture_b != 0 && visible_buffer == h.picture_a) {
    target = h.picture_b;
  }
  if (next_visible_buffer != nullptr) {
    *next_visible_buffer = target;
  }

  if (h.street != 0) {
    out.push_back(f54_show_call(h.street, true));
    out.push_back(f54_text_call(h.street, frame.guidance.road));
  }
  if (h.distance != 0) {
    out.push_back(f54_show_call(h.distance, true));
    out.push_back(f54_text_call(h.distance, frame.guidance.distance_text));
  }
  if (h.unit != 0) {
    out.push_back(f54_show_call(h.unit, true));
    out.push_back(
        f54_text_call(h.unit, f54_unit_label(frame.guidance.display_distance_unit)));
  }

  const std::vector<F54MostCall> pic =
      f54_draw_picture_calls(frame, target, canvas_width, canvas_height);
  out.insert(out.end(), pic.begin(), pic.end());

  if (visible_buffer != 0 && visible_buffer != target) {
    out.push_back(f54_swap_call(visible_buffer, target));
  } else {
    out.push_back(f54_show_call(target, true));
  }
  out.push_back(f54_show_call(h.frame, true));
  return out;
}

char f54_gear_glyph(std::uint8_t gearbox) {
  switch (gearbox) {
    case 1: return 'N';
    case 2: return 'R';
    case 3: return 'P';
    default: break;
  }
  if (gearbox >= 5 && gearbox <= 13) return static_cast<char>('1' + (gearbox - 5));
  return 0;
}

std::vector<F54MostCall> f54_gear_frame_calls(
    const F54HandleMap& h, std::uint16_t visible_buffer,
    std::uint16_t* next_visible_buffer, char glyph, std::uint16_t canvas_width,
    std::uint16_t canvas_height, int rev_lit, int rev_warn_from,
    const std::string& mode_text, int turn) {
  std::vector<F54MostCall> out;
  if (h.frame == 0 || h.picture_a == 0) return out;
  // Seven segments a..g (bit 0..6) plus a diagonal for N and a leg for R.
  unsigned seg = 0;
  bool diagonal = false, leg = false;
  switch (glyph) {
    case '1': seg = 0; break;  // one centred bar, drawn below
    case '2': seg = 0x5b; break;
    case '3': seg = 0x4f; break;
    case '4': seg = 0x66; break;
    case '5': seg = 0x6d; break;
    case '6': seg = 0x7d; break;
    case '7': seg = 0x07; break;
    case '8': seg = 0x7f; break;
    case '9': seg = 0x6f; break;
    case 'P': seg = 0x73; break;
    case 'R': seg = 0x73; leg = true; break;
    case 'N': seg = 0x36; diagonal = true; break;
    case ' ': seg = 0; break;  // the screen without the gear
    default: return out;
  }
  std::uint16_t target = h.picture_a;
  if (h.picture_b != 0 && visible_buffer == h.picture_a) target = h.picture_b;
  if (next_visible_buffer != nullptr) *next_visible_buffer = target;

  if (h.street != 0) {
    out.push_back(f54_show_call(h.street, false));
  }
  if (h.distance != 0) out.push_back(f54_show_call(h.distance, false));
  if (h.unit != 0) out.push_back(f54_show_call(h.unit, false));
  out.push_back(f54_empty_call(target));
  out.push_back(f54_line_call(target, 0));

  auto quad = [&](std::uint16_t ax, std::uint16_t ay, std::uint16_t bx, std::uint16_t by,
                  std::uint16_t cx, std::uint16_t cy, std::uint16_t dx, std::uint16_t dy) {
    std::vector<F54Point> p(4);
    p[0].x = ax; p[0].y = ay; p[1].x = bx; p[1].y = by;
    p[2].x = cx; p[2].y = cy; p[3].x = dx; p[3].y = dy;
    out.push_back(f54_polygon_call(target, p));
  };
  const bool band = rev_lit >= 0;
  if (band) {
    // Laid out on the car's 126 x 77 picture, scaled to other sizes. Three cells
    // climb from (6,56) to (24,15), nine run along the top to x = 122; the 13
    // rows above the top run are for the drive mode.
    auto sx = [&](int v) { return static_cast<std::uint16_t>(v * canvas_width / 126); };
    auto sy = [&](int v) { return static_cast<std::uint16_t>(v * canvas_height / 77); };
    // A cell is its four corners with each corner cut off a quarter of the way
    // along both edges: eight points, which reads as rounded at this size.
    auto round = [&](const int c[4][2]) {
      std::vector<F54Point> p;
      for (int k = 0; k < 4; ++k) {
        for (int side = 3; side >= 1; side -= 2) {  // towards the previous corner, then the next
          const int* o = c[(k + side) % 4];
          F54Point q;
          q.x = sx(c[k][0] + (o[0] - c[k][0]) / 4);
          q.y = sy(c[k][1] + (o[1] - c[k][1]) / 4);
          p.push_back(q);
        }
      }
      out.push_back(f54_polygon_call(target, p));
    };
    auto cell = [&](int i) {
      if (i < 3) {  // top-left, top-right, bottom-right, bottom-left, like every quad here
        const int xb = 6 + 6 * i, yb = 56 - (i * 42 + 1) / 3 - 1;
        const int xt = 6 + 6 * (i + 1), yt = 56 - ((i + 1) * 42) / 3 + 1;
        const int c[4][2] = {{xt - 1, yt}, {xt + 10, yt}, {xb + 10, yb}, {xb - 1, yb}};
        round(c);
      } else {
        const int x = 34 + (i - 3) * 10;
        const int c[4][2] = {{x, 13}, {x + 8, 13}, {x + 8, 23}, {x, 23}};
        round(c);
      }
    };
    // One fill colour per run of cells: lit white, lit amber, unlit grey.
    int colour = -1;
    for (int i = 0; i < kRevCells; ++i) {
      const int want = i >= rev_lit ? kHudColorDim
                       : i >= rev_warn_from ? kHudColorAccent : kHudColorMain;
      if (want != colour) {
        out.push_back(f54_fill_call(target, static_cast<std::uint8_t>(want)));
        colour = want;
      }
      cell(i);
    }
  }
  out.push_back(f54_fill_call(
      target, band && rev_warn_from <= 0 ? kHudColorAccent : kHudColorMain));

  // Glyph box, stroke = height / 7. Alone: three quarters of the canvas height,
  // centred. Under a rev band: the space below the band, centred under its top run.
  const std::uint16_t gh = band ? static_cast<std::uint16_t>(canvas_height * 49 / 77)
                                : static_cast<std::uint16_t>(canvas_height * 3 / 4);
  const std::uint16_t gw = static_cast<std::uint16_t>(gh * 3 / 5);
  const std::uint16_t t = static_cast<std::uint16_t>(gh / 7);
  const std::uint16_t x0 = band ? static_cast<std::uint16_t>(canvas_width * 78 / 126 - gw / 2)
                                : static_cast<std::uint16_t>((canvas_width - gw) / 2);
  const std::uint16_t y0 = band ? static_cast<std::uint16_t>(canvas_height * 25 / 77)
                                : static_cast<std::uint16_t>((canvas_height - gh) / 2);
  const std::uint16_t x1 = static_cast<std::uint16_t>(x0 + gw);
  const std::uint16_t y1 = static_cast<std::uint16_t>(y0 + gh);
  const std::uint16_t ym = static_cast<std::uint16_t>(y0 + gh / 2);
  const std::uint16_t half = static_cast<std::uint16_t>(t / 2);
  // The glyph leans 12 % to the right and its outer corners are quarter circles
  // where two strokes meet (BMW's cluster digits do both).
  auto gpoly = [&](const std::vector<std::pair<int, int> >& pts) {
    std::vector<F54Point> p(pts.size());
    for (std::size_t k = 0; k < pts.size(); ++k) {
      // rounded to nearest, the same way above and below the middle
      const int x = pts[k].first + ((static_cast<int>(ym) - pts[k].second) * 12 + 100050) / 100 - 1000;
      p[k].x = static_cast<std::uint16_t>(x < 0 ? 0 : x);
      p[k].y = static_cast<std::uint16_t>(pts[k].second);
    }
    out.push_back(f54_polygon_call(target, p));
  };
  auto rect = [&](int ax, int ay, int bx, int by) {
    gpoly({{ax, ay}, {bx, ay}, {bx, by}, {ax, by}});
  };
  const int X0 = x0, X1 = x1, Y0 = y0, Y1 = y1, YM = ym, T = t, H = half;
  const int C = 2 * T;  // corner radius
  // One corner of the box, C x C: (cx, cy) is its outer corner, (dx, dy) points
  // inwards. Both strokes lit = a quarter ring (two convex pieces, the HUD is
  // only trusted with those), one = that stroke carried on to the corner.
  auto corner = [&](int cx, int cy, int dx, int dy, bool horizontal, bool vertical) {
    if (horizontal && vertical) {
      auto px = [&](int hundredths) { return cx + dx * C * hundredths / 100; };
      auto py = [&](int hundredths) { return cy + dy * C * hundredths / 100; };
      const int ix = cx + dx * T * 115 / 100, iy = cy + dy * T * 115 / 100;  // inner corner, eased
      // outer arc at 0, 22.5, 45 degrees, then at 45, 67.5, 90
      gpoly({{px(0), py(100)}, {px(8), py(62)}, {px(29), py(29)}, {ix, iy}, {cx + dx * T, py(100)}});
      gpoly({{px(29), py(29)}, {px(62), py(8)}, {px(100), py(0)}, {px(100), cy + dy * T}, {ix, iy}});
    } else if (horizontal) {
      rect(dx > 0 ? cx : cx - C, dy > 0 ? cy : cy - T, dx > 0 ? cx + C : cx, dy > 0 ? cy + T : cy);
    } else if (vertical) {
      rect(dx > 0 ? cx : cx - T, dy > 0 ? cy : cy - C, dx > 0 ? cx + T : cx, dy > 0 ? cy + C : cy);
    }
  };
  const bool sa = seg & 0x01, sb = seg & 0x02, sc = seg & 0x04, sd = seg & 0x08;
  const bool se = seg & 0x10, sf = seg & 0x20, sg = seg & 0x40;
  if (sa) rect(X0 + C, Y0, X1 - C, Y0 + T);        // a top
  if (sb) rect(X1 - T, Y0 + C, X1, YM + H);        // b upper right
  if (sc) rect(X1 - T, YM - H, X1, Y1 - C);        // c lower right
  if (sd) rect(X0 + C, Y1 - T, X1 - C, Y1);        // d bottom
  if (se) rect(X0, YM - H, X0 + T, Y1 - C);        // e lower left
  if (sf) rect(X0, Y0 + C, X0 + T, YM + H);        // f upper left
  if (sg) rect(X0, YM - H, X1, YM + H);            // g middle
  corner(X0, Y0, 1, 1, sa, sf);
  corner(X1, Y0, -1, 1, sa, sb);
  corner(X0, Y1, 1, -1, sd, se);
  corner(X1, Y1, -1, -1, sd, sc);
  if (glyph == '1') rect((X0 + X1 - T) / 2, Y0, (X0 + X1 + T) / 2, Y1);
  if (diagonal) gpoly({{X0, Y0}, {X0 + T, Y0}, {X1, Y1}, {X1 - T, Y1}});
  if (leg) gpoly({{X0 + T, YM}, {X0 + 2 * T, YM}, {X1, Y1}, {X1 - T, Y1}});

  if (!mode_text.empty()) {
    // Stroke font on a 5 x 7 grid, {x, y, w, h} per stroke; a cell is 2 px wide
    // and 10/7 px high on the 126 x 77 picture, letters 12 px apart.
    struct Glyph { char c; int n; int r[7][4]; };
    static const Glyph font[] = {
        {'S', 5, {{0,0,5,1},{0,1,1,2},{0,3,5,1},{4,4,1,2},{0,6,5,1}}},
        {'P', 4, {{0,0,1,7},{1,0,4,1},{4,1,1,2},{1,3,4,1},{0,0,0,0}}},
        {'O', 4, {{0,0,1,7},{4,0,1,7},{1,0,3,1},{1,6,3,1},{0,0,0,0}}},
        {'R', 7, {{0,0,1,7},{1,0,3,1},{4,1,1,2},{1,3,3,1},{2,4,1,1},{3,5,1,1},{4,6,1,1}}},
        {'T', 2, {{0,0,5,1},{2,1,1,6},{0,0,0,0},{0,0,0,0},{0,0,0,0}}},
        {'E', 4, {{0,0,1,7},{1,0,4,1},{1,3,3,1},{1,6,4,1},{0,0,0,0}}},
        {'C', 3, {{0,0,1,7},{1,0,4,1},{1,6,4,1},{0,0,0,0},{0,0,0,0}}},
        {'+', 2, {{0,3,5,1},{2,1,1,5},{0,0,0,0},{0,0,0,0},{0,0,0,0}}},
    };
    const int width = static_cast<int>(mode_text.size()) * 12 - 2;
    int x = (band ? 78 : 63) - width / 2;
    for (char c : mode_text) {
      for (const Glyph& g : font) {
        if (g.c != c) continue;
        for (int k = 0; k < g.n; ++k) {
          const int* r = g.r[k];
          const int xa = x + r[0] * 2, xb = xa + r[2] * 2;
          const int ya = 1 + r[1] * 10 / 7, yb = 1 + (r[1] + r[3]) * 10 / 7;
          quad(static_cast<std::uint16_t>(xa * canvas_width / 126),
               static_cast<std::uint16_t>(ya * canvas_height / 77),
               static_cast<std::uint16_t>(xb * canvas_width / 126),
               static_cast<std::uint16_t>(ya * canvas_height / 77),
               static_cast<std::uint16_t>(xb * canvas_width / 126),
               static_cast<std::uint16_t>(yb * canvas_height / 77),
               static_cast<std::uint16_t>(xa * canvas_width / 126),
               static_cast<std::uint16_t>(yb * canvas_height / 77));
        }
      }
      x += 12;
    }
  }
  if ((turn & 3) != 0) {
    // Triangles beside the glyph, pointing away from it.
    out.push_back(f54_fill_call(target, kHudColorAccent));
    const int half = canvas_height * 10 / 77, len = canvas_width * 18 / 126;
    const int gap = canvas_width * 8 / 126, cy = y0 + gh / 2;
    for (int side = 0; side < 2; ++side) {
      if ((turn & (1 << side)) == 0) continue;
      const int base = side == 0 ? x0 - gap : x0 + gw + gap;
      const int tip = side == 0 ? base - len : base + len;
      std::vector<F54Point> p(3);
      p[0].x = static_cast<std::uint16_t>(base); p[0].y = static_cast<std::uint16_t>(cy - half);
      p[1].x = static_cast<std::uint16_t>(tip);  p[1].y = static_cast<std::uint16_t>(cy);
      p[2].x = static_cast<std::uint16_t>(base); p[2].y = static_cast<std::uint16_t>(cy + half);
      out.push_back(f54_polygon_call(target, p));
    }
  }
  if (visible_buffer != 0 && visible_buffer != target) {
    out.push_back(f54_swap_call(visible_buffer, target));
  } else {
    out.push_back(f54_show_call(target, true));
  }
  out.push_back(f54_show_call(h.frame, true));
  return out;
}

std::vector<F54MostCall> f54_clear_frame_calls(const F54HandleMap& handles,
                                               std::uint16_t visible_buffer) {
  (void)visible_buffer;
  std::vector<F54MostCall> out;
  if (handles.frame != 0) {
    out.push_back(f54_show_call(handles.frame, false));
  }
  if (handles.picture_a != 0) {
    out.push_back(f54_show_call(handles.picture_a, false));
    out.push_back(f54_empty_call(handles.picture_a));
  }
  if (handles.picture_b != 0) {
    out.push_back(f54_show_call(handles.picture_b, false));
    out.push_back(f54_empty_call(handles.picture_b));
  }
  if (handles.street != 0) {
    out.push_back(f54_show_call(handles.street, false));
    out.push_back(f54_text_call(handles.street, ""));
  }
  if (handles.distance != 0) {
    out.push_back(f54_show_call(handles.distance, false));
    out.push_back(f54_text_call(handles.distance, ""));
  }
  if (handles.unit != 0) {
    out.push_back(f54_show_call(handles.unit, false));
    out.push_back(f54_text_call(handles.unit, ""));
  }
  if (handles.frame != 0) {
    out.push_back(f54_show_call(handles.frame, false));
  }
  return out;
}

}  // namespace entryevo
