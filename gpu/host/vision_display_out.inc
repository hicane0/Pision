// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pision's methods of DisplayOut (display_out.hpp), which includes this file once, inside the class and in its
// private part: what is sent with a frame and ahead of it, the frames drawn into the app's own images
// (vulkan_direct.h), and the word to the app that pipelines are being made. They are here and not in a class
// of their own because they work on the link, the lock and the counts that DisplayOut keeps to itself.

  // Pision: what goes ahead of frame `seq` of `swap`: its time and its view, where the app takes them.
  bool send_ahead_locked(uint32_t seq, uint32_t swap, uint64_t not_before_ns, bool sure) {
    bool ok = true;
    // The frame's time goes ahead of it, to an app that keeps frames to their times.
    if (not_before_ns && paces_frames_) {
      DisplayPacket p = {kDisplayFrameTime, seq, static_cast<uint32_t>(not_before_ns),
                         static_cast<uint32_t>(not_before_ns >> 32), 0};
      ok = send(link_, &p, sizeof p, MSG_NOSIGNAL) == static_cast<ssize_t>(sizeof p);
    }
    // An ambiguous image retires the earliest candidate for accounting only (SwapImages).
    // Let XR keep the last image and its own pose until the match is certain again.
    if (ok && swap && takes_views_ && !sure) {
      if (++uncertain_ <= 5 || uncertain_ % 256 == 0)
        say_("the display: %u pictures without a certain match to a view", uncertain_);
    }
    if (ok && sure && swap && takes_views_ && views_[swap % kViews].swap == swap) {
      DisplayPacket p[2] = {{kDisplayViewPlace, 0, 0, 0, 0}, {kDisplayViewTurn, 0, 0, 0, 0}};
      const FrameView& view = views_[swap % kViews].view;
      memcpy(&p[0].a, view.position, sizeof view.position);
      p[0].d = view.kind | view.flags << 8 | static_cast<uint32_t>(view.room) << 16;
      memcpy(&p[1].a, view.orientation, sizeof view.orientation);
      for (const DisplayPacket& one : p)
        ok = ok && send(link_, &one, sizeof one, MSG_NOSIGNAL) == static_cast<ssize_t>(sizeof one);
    }
    return ok;
  }

  // The frame's packet, with its fence (-1: none), which stays the caller's.
  bool send_packet_locked(const DisplayPacket& p, int fence) {
    iovec iov = {const_cast<DisplayPacket*>(&p), sizeof p};
    msghdr msg = {};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
    if (fence >= 0) {
      msg.msg_control = control;
      msg.msg_controllen = sizeof control;
      cmsghdr* cm = CMSG_FIRSTHDR(&msg);
      cm->cmsg_level = SOL_SOCKET;
      cm->cmsg_type = SCM_RIGHTS;
      cm->cmsg_len = CMSG_LEN(sizeof(int));
      memcpy(CMSG_DATA(cm), &fence, sizeof(int));
    }
    return sendmsg(link_, &msg, MSG_NOSIGNAL) == static_cast<ssize_t>(sizeof p);
  }

  void count_frame_locked(bool into_app) {
    ++frames_;
    if (into_app) ++into_app_;
    const double t = now();
    if (!since_) since_ = t;
    if (t - since_ >= 1.0) {
      char direct[48] = "";
      if (direct_) snprintf(direct, sizeof direct, ", %u into its own images", into_app_);
      say_("the display: %u frames to the app in %.2f s%s (%u presents asked, %u released, %u dropped, %u waits "
          "for release, %zu held, at most %zu of %d)",
          frames_, t - since_, direct, presented_, released_, dropped_, waited_, held_.size() + held_ahb_.size(), most_held_, images_);
      reset_counts_locked(t);
    }
  }

  // Pision: the window's thread: a present drawn into image `index` of the app's set `set` (vulkan_direct.c).
  void drawn_into_app(uint32_t set, uint32_t index, int fence) {
    std::lock_guard<std::mutex> hold(lock_);
    const int64_t at = mono_ns();
    uint64_t not_before_ns = 0;
    bool sure = false;
    const uint32_t swap = presents_.image(at, at, &not_before_ns, &sure);
    bool ok = link_ >= 0 && showing_ && !hidden_;
    if (ok) {
      // Such an app shows the frames itself, and neither tells of the glass nor keeps a frame's time.
      const uint32_t seq = ++seq_;
      ok = send_ahead_locked(seq, swap, not_before_ns, sure) &&
           send_packet_locked({kDisplayImageFrame, set, index, seq,
                               (fence >= 0 ? kDisplayAcquireFence : 0u) | kDisplayTakesImages},
                              fence);
      if (ok) {
        direct_->sent(seq, 1);
        if (swap) shown_locked({swap, 0, 0});
        count_frame_locked(true);
      } else {
        shutdown(link_, SHUT_RDWR);
      }
    }
    if (!ok) {
      direct_->not_sent();
      ++dropped_;
    }
    if (fence >= 0) close(fence);
  }

  // Pision: each second in which the driver spent more than a little time making pipelines, the app hears of it: a
  // picture that has to wait for one is no sign that visionOS hangs (app/xr/jni/xr_hang.h).
  void making_loop(IdroidPipelinesMade made) {
    pthread_setname_np(pthread_self(), "display-making");
    for (uint64_t before = made();;) {
      std::this_thread::sleep_for(std::chrono::seconds(1));
      const uint64_t all = made(), ms = (all - before) / 1000000;
      before = all;
      if (ms < kMakingToldMs) continue;
      const DisplayPacket p = {kDisplayMaking, static_cast<uint32_t>(ms), 0, 0, 0};
      std::lock_guard<std::mutex> hold(lock_);
      if (link_ >= 0 && takes_making_) send(link_, &p, sizeof p, MSG_NOSIGNAL | MSG_DONTWAIT);
    }
  }
  static constexpr uint64_t kMakingToldMs = 300;
