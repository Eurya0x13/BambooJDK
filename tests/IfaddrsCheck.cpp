#include <errno.h>
#include <ifaddrs.h>
#include <linux/if_packet.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int allocations;
static int live_allocations;
static int fail_at = -1;
static void* test_allocate(size_t size) {
  if (allocations++ == fail_at) return nullptr;
  void* ptr = malloc(size);
  if (ptr != nullptr) ++live_allocations;
  return ptr;
}
static void test_free(void* ptr) {
  if (ptr != nullptr) --live_allocations;
  free(ptr);
  errno = EIO; // Verify cleanup preserves the original allocation error.
}

// Apps may be denied NETLINK_ROUTE on Android. Exercise the same parser with
// deterministic kernel-shaped replies as well as with the real host socket.
static bool fake_netlink;
static int request_type;
static bool sent_reply;
static const int fake_fd = 76543;
static int test_socket(int domain, int type, int protocol) {
  return fake_netlink ? fake_fd : socket(domain, type, protocol);
}
static ssize_t test_send(int fd, const void* data, size_t size, int flags) {
  if (fd != fake_fd) return send(fd, data, size, flags);
  request_type = static_cast<const nlmsghdr*>(data)->nlmsg_type;
  sent_reply = false;
  return static_cast<ssize_t>(size);
}
static ssize_t test_recv(int fd, void* data, size_t size, int flags) {
  if (fd != fake_fd) return recv(fd, data, size, flags);
  memset(data, 0, size);
  nlmsghdr* hdr = static_cast<nlmsghdr*>(data);
  if (sent_reply) {
    hdr->nlmsg_len = NLMSG_LENGTH(0);
    hdr->nlmsg_type = NLMSG_DONE;
    return hdr->nlmsg_len;
  }
  sent_reply = true;
  if (request_type == RTM_GETLINK) {
    hdr->nlmsg_type = RTM_NEWLINK;
    hdr->nlmsg_len = NLMSG_LENGTH(sizeof(ifinfomsg));
    ifinfomsg* info = static_cast<ifinfomsg*>(NLMSG_DATA(hdr));
    info->ifi_index = 1;
    rtattr* attr = reinterpret_cast<rtattr*>(static_cast<char*>(data) + NLMSG_ALIGN(hdr->nlmsg_len));
    attr->rta_type = IFLA_IFNAME;
    attr->rta_len = RTA_LENGTH(3);
    memcpy(RTA_DATA(attr), "lo", 3);
    hdr->nlmsg_len = NLMSG_ALIGN(hdr->nlmsg_len) + RTA_ALIGN(attr->rta_len);
    attr = reinterpret_cast<rtattr*>(static_cast<char*>(data) + hdr->nlmsg_len);
    attr->rta_type = IFLA_ADDRESS;
    attr->rta_len = RTA_LENGTH(6);
    hdr->nlmsg_len += RTA_ALIGN(attr->rta_len);
  } else if (request_type == RTM_GETADDR) {
    hdr->nlmsg_type = RTM_NEWADDR;
    hdr->nlmsg_len = NLMSG_LENGTH(sizeof(ifaddrmsg));
    ifaddrmsg* info = static_cast<ifaddrmsg*>(NLMSG_DATA(hdr));
    info->ifa_index = 1;
    info->ifa_family = AF_INET;
    info->ifa_prefixlen = 8;
    rtattr* attr = reinterpret_cast<rtattr*>(static_cast<char*>(data) + NLMSG_ALIGN(hdr->nlmsg_len));
    attr->rta_type = IFA_ADDRESS;
    attr->rta_len = RTA_LENGTH(4);
    const uint8_t address[] = {127, 0, 0, 1};
    memcpy(RTA_DATA(attr), address, sizeof(address));
    hdr->nlmsg_len = NLMSG_ALIGN(hdr->nlmsg_len) + RTA_ALIGN(attr->rta_len);
  } else {
    errno = EINVAL;
    return -1;
  }
  return hdr->nlmsg_len;
}
static int test_close(int fd) { return fd == fake_fd ? 0 : close(fd); }
#define socket test_socket
#define send test_send
#define recv test_recv
#define close test_close

#define NEW_C_HEAP_OBJ_RETURN_NULL(type, flags) static_cast<type*>(test_allocate(sizeof(type)))
#define NEW_C_HEAP_ARRAY_RETURN_NULL(type, size, flags) static_cast<type*>(test_allocate((size) * sizeof(type)))
#define FREE_C_HEAP_OBJ(ptr) test_free(ptr)
#define FREE_C_HEAP_ARRAY(type, ptr) test_free(ptr)
#define getifaddrs bamboo_test_getifaddrs
#define freeifaddrs bamboo_test_freeifaddrs
void freeifaddrs(ifaddrs* list);
#include "ifaddrs_under_test.inc"

static int run_test(bool fake) {
  fake_netlink = fake;
  allocations = 0;
  fail_at = -1;
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) != 0 || list == nullptr) {
    perror("enumerating interfaces");
    return 1;
  }
  int count = 0;
  int packet_count = 0;
  for (ifaddrs* p = list; p != nullptr; p = p->ifa_next) {
    if (p->ifa_addr != nullptr && p->ifa_addr->sa_family == AF_PACKET && p->ifa_name != nullptr) {
      ++packet_count;
    }
    ++count;
  }
  int total_allocations = allocations;
  freeifaddrs(list);
  if (live_allocations != 0 || count == 0 || packet_count == 0 || total_allocations < 3) return 2;

  // Each possible allocation failure must return ENOMEM and release earlier nodes.
  for (int failure = 0; failure < total_allocations; ++failure) {
    allocations = 0;
    fail_at = failure;
    errno = 0;
    list = nullptr;
    if (getifaddrs(&list) != -1 || errno != ENOMEM || list != nullptr || live_allocations != 0) {
      fprintf(stderr, "failure=%d errno=%d list=%p live=%d\n", failure, errno,
              static_cast<void*>(list), live_allocations);
      return 3;
    }
  }
  printf("PASS %s network interface enumeration: %d entries, %d allocation failure paths\n",
         fake ? "simulated" : "real", count, total_allocations);
  return 0;
}

int main() {
  if (run_test(true) != 0) return 1;
  if (getenv("BAMBOO_FAKE_NETLINK_ONLY") == nullptr && run_test(false) != 0) return 1;
  return 0;
}
