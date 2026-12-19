# GRUB 2.12

Source/archive SHA256: docs/dependencies.json. Upstream license retained.

The downloaded release archive did not include the empty
`grub-core/extra_deps.lst` required by its out-of-tree makefile. The empty
file was restored according to the upstream ChangeLog entry 2023-12-05
(Oliver Steffen), which describes this list as initially empty. No boot
protocol, verifier or cryptographic code was changed.
