/*
 * SPDX-License-Identifier: AGPL-3.0-only
 * Copyright (C) 2026 D-Modem Authors
 *
 *    secure.c - the access list of the engine's device and of the USB
 *               device (dm_secure_device): on Windows 2000 and XP, only
 *               SYSTEM and the Administrators group can open them.
 *
 *    Windows 98 SE and ME have no access lists: there, this file does
 *    nothing.  The driver must load on 98 SE and ME, so it cannot import
 *    a function that only Windows 2000 and XP have (make check).  On 2000
 *    and XP, this file finds these functions in the kernel's export table
 *    when it needs them: ObOpenObjectByPointer, ZwSetSecurityObject and
 *    the Rtl functions that make the access list.
 *
 *    The access list ("D:P(A;;FA;;;SY)(A;;FA;;;BA)" in SDDL):
 *      - SYSTEM (S-1-5-18): all file access;
 *      - Administrators (S-1-5-32-544): all file access;
 *      - no other entries, and no entries from the parent.
 *    The device has FILE_DEVICE_SECURE_OPEN, so the list also applies to
 *    a name under the device (\Device\DModemEngine0\x).
 *
 *    To let all users open the devices again (the behaviour of 0.2.0
 *    and before), set the DWORD value OpenToAllUsers = 1 in the device's
 *    driver key.  Refer to docs/design.md, "Who can open the devices".
 *
 */

#include "dm_nt.h"

#include <ntimage.h>

#ifndef OBJ_KERNEL_HANDLE
#define OBJ_KERNEL_HANDLE 0x00000200L
#endif

/* the start of the kernel's LDR_DATA_TABLE_ENTRY (DriverObject->
   DriverSection) on Windows 2000 and XP, x86: the fields this file reads */
struct ldr_entry {
	LIST_ENTRY load_order;
	LIST_ENTRY memory_order;
	LIST_ENTRY init_order;
	PUCHAR base;
	PVOID entry_point;
	ULONG size;
};

typedef NTSTATUS (NTAPI *ob_open_fn)(PVOID, ULONG, PVOID, ACCESS_MASK,
				     PVOID, KPROCESSOR_MODE, PHANDLE);
typedef NTSTATUS (NTAPI *zw_set_security_fn)(HANDLE, ULONG, PVOID);
typedef NTSTATUS (NTAPI *rtl_create_sd_fn)(PVOID, ULONG);
typedef NTSTATUS (NTAPI *rtl_create_acl_fn)(PACL, ULONG, ULONG);
typedef NTSTATUS (NTAPI *rtl_add_ace_fn)(PACL, ULONG, ACCESS_MASK, PVOID);
typedef NTSTATUS (NTAPI *rtl_set_dacl_fn)(PVOID, BOOLEAN, PACL, BOOLEAN);

/* a SID with at most two sub-authorities */
struct small_sid {
	UCHAR revision;
	UCHAR count;
	UCHAR authority[6];
	ULONG sub[2];
};

/* an absolute security descriptor (SECURITY_DESCRIPTOR of ntifs.h,
   which ntddk.h does not have) */
struct abs_sd {
	UCHAR revision;
	UCHAR sbz1;
	USHORT control;
	PVOID owner;
	PVOID group;
	PACL sacl;
	PACL dacl;
};

/* S-1-5-18, SYSTEM */
static struct small_sid sid_system = { 1, 1, { 0, 0, 0, 0, 0, 5 },
				       { 18, 0 } };
/* S-1-5-32-544, the Administrators group */
static struct small_sid sid_admins = { 1, 2, { 0, 0, 0, 0, 0, 5 },
				       { 32, 544 } };

/* the length of a SID (8 octets and 4 for each sub-authority) */
#define SID_LEN(s) (8u + 4u * (s)->count)

/* the access list: its header, then two ACEs (each a 4-octet header,
   a mask and the SID) */
#define DACL_LEN (sizeof(ACL) + \
	2 * (4u + sizeof(ACCESS_MASK)) + \
	SID_LEN(&sid_system) + SID_LEN(&sid_admins))

/*
 * kernel_image - find the kernel's image (ntoskrnl.exe) in the list of
 * loaded modules.  drv is this driver's object.  The kernel is the
 * module that holds the address of IoCreateDevice.  Returns the entry,
 * or NULL if no entry holds the address.  Only for Windows 2000 and XP.
 */
static const struct ldr_entry *kernel_image(PDRIVER_OBJECT drv)
{
	const struct ldr_entry *self = drv->DriverSection, *e;
	ULONG_PTR addr = (ULONG_PTR)&IoCreateDevice;
	unsigned n;

	if (!self)
		return NULL;
	/* (the list also holds its head, PsLoadedModuleList, which is not
	   an entry: its "base" and "size" are other data of the kernel,
	   which the address test does not match) */
	e = (const struct ldr_entry *)self->load_order.Flink;
	for (n = 0; n < 1024 && e && e != self; n++) {
		if (addr >= (ULONG_PTR)e->base &&
		    addr - (ULONG_PTR)e->base < e->size)
			return e;
		e = (const struct ldr_entry *)e->load_order.Flink;
	}
	return NULL;
}

/*
 * kernel_export - find the exported function name in the image k.
 * Every offset is checked against the image's size.  Returns its
 * address, or NULL if the image does not export it.
 */
static PVOID kernel_export(const struct ldr_entry *k, const char *name)
{
	const PUCHAR b = k->base;
	const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)b;
	const IMAGE_NT_HEADERS32 *nt;
	const IMAGE_EXPORT_DIRECTORY *ex;
	const ULONG *names, *funcs;
	const USHORT *ords;
	ULONG rva, i, j;

	if (k->size < 0x1000 || dos->e_magic != IMAGE_DOS_SIGNATURE ||
	    (ULONG)dos->e_lfanew > k->size - sizeof(*nt))
		return NULL;
	nt = (const IMAGE_NT_HEADERS32 *)(b + dos->e_lfanew);
	if (nt->Signature != IMAGE_NT_SIGNATURE ||
	    nt->OptionalHeader.NumberOfRvaAndSizes <=
	    IMAGE_DIRECTORY_ENTRY_EXPORT)
		return NULL;
	rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT]
		.VirtualAddress;
	if (!rva || rva > k->size - sizeof(*ex))
		return NULL;
	ex = (const IMAGE_EXPORT_DIRECTORY *)(b + rva);
	if (ex->AddressOfNames > k->size ||
	    ex->NumberOfNames > (k->size - ex->AddressOfNames) / 4 ||
	    ex->AddressOfNameOrdinals > k->size ||
	    ex->NumberOfNames > (k->size - ex->AddressOfNameOrdinals) / 2 ||
	    ex->AddressOfFunctions > k->size ||
	    ex->NumberOfFunctions > (k->size - ex->AddressOfFunctions) / 4)
		return NULL;
	names = (const ULONG *)(b + ex->AddressOfNames);
	ords = (const USHORT *)(b + ex->AddressOfNameOrdinals);
	funcs = (const ULONG *)(b + ex->AddressOfFunctions);
	for (i = 0; i < ex->NumberOfNames; i++) {
		const char *s;

		if (names[i] >= k->size)
			continue;
		s = (const char *)(b + names[i]);
		for (j = 0; names[i] + j < k->size && name[j] &&
			    s[j] == name[j]; j++)
			;
		if (name[j] || names[i] + j >= k->size || s[j])
			continue;
		if (ords[i] >= ex->NumberOfFunctions ||
		    funcs[ords[i]] == 0 || funcs[ords[i]] >= k->size)
			return NULL;
		return b + funcs[ords[i]];
	}
	return NULL;
}

/*
 * open_to_all_users - read the DWORD value OpenToAllUsers of the driver
 * key of pdo.  Returns TRUE if the value is not 0.
 */
static BOOLEAN open_to_all_users(PDEVICE_OBJECT pdo)
{
	return pdo && dm_driver_key_flag(pdo, L"OpenToAllUsers") != 0;
}

/*
 * dm_secure_device - set the access list of dev to SYSTEM and
 * Administrators only (Windows 2000 and XP).  Call it while dev still
 * has DO_DEVICE_INITIALIZING, before its symbolic link exists.  pdo is
 * the devnode whose driver key can have OpenToAllUsers = 1.  Returns
 * STATUS_SUCCESS, or an error: then do not use dev.
 */
NTSTATUS dm_secure_device(PDEVICE_OBJECT dev, PDEVICE_OBJECT pdo)
{
	const struct ldr_entry *k;
	ob_open_fn ob_open;
	zw_set_security_fn zw_set_security;
	rtl_create_sd_fn rtl_create_sd;
	rtl_create_acl_fn rtl_create_acl;
	rtl_add_ace_fn rtl_add_ace;
	rtl_set_dacl_fn rtl_set_dacl;
	struct abs_sd sd;
	PACL dacl;
	HANDLE h;
	NTSTATUS st;

	/* 98 SE (WDM 1.0) and ME (WDM 1.05) have no access lists; 2000 has
	   WDM 1.10 */
	if (!IoIsWdmVersionAvailable(1, 0x10))
		return STATUS_SUCCESS;
	if (open_to_all_users(pdo))
		return STATUS_SUCCESS;

	k = kernel_image(dev->DriverObject);
	if (!k)
		return STATUS_PROCEDURE_NOT_FOUND;
	ob_open = (ob_open_fn)kernel_export(k, "ObOpenObjectByPointer");
	zw_set_security =
		(zw_set_security_fn)kernel_export(k, "ZwSetSecurityObject");
	rtl_create_sd = (rtl_create_sd_fn)
		kernel_export(k, "RtlCreateSecurityDescriptor");
	rtl_create_acl = (rtl_create_acl_fn)kernel_export(k, "RtlCreateAcl");
	rtl_add_ace = (rtl_add_ace_fn)kernel_export(k,
						    "RtlAddAccessAllowedAce");
	rtl_set_dacl = (rtl_set_dacl_fn)
		kernel_export(k, "RtlSetDaclSecurityDescriptor");
	if (!ob_open || !zw_set_security || !rtl_create_sd ||
	    !rtl_create_acl || !rtl_add_ace || !rtl_set_dacl)
		return STATUS_PROCEDURE_NOT_FOUND;

	dacl = ExAllocatePoolWithTag(PagedPool, DACL_LEN, DM_TAG);
	if (!dacl)
		return STATUS_INSUFFICIENT_RESOURCES;
	st = rtl_create_acl(dacl, DACL_LEN, ACL_REVISION);
	if (NT_SUCCESS(st))
		st = rtl_add_ace(dacl, ACL_REVISION, FILE_ALL_ACCESS,
				 &sid_system);
	if (NT_SUCCESS(st))
		st = rtl_add_ace(dacl, ACL_REVISION, FILE_ALL_ACCESS,
				 &sid_admins);
	if (NT_SUCCESS(st))
		st = rtl_create_sd(&sd, SECURITY_DESCRIPTOR_REVISION);
	if (NT_SUCCESS(st))
		st = rtl_set_dacl(&sd, TRUE, dacl, FALSE);
	if (NT_SUCCESS(st)) {
		/* (the device is still initializing: no handle to it but
		   this one) */
		st = ob_open(dev, OBJ_KERNEL_HANDLE, NULL, WRITE_DAC, NULL,
			     KernelMode, &h);
		if (NT_SUCCESS(st)) {
			st = zw_set_security(h, DACL_SECURITY_INFORMATION,
					     &sd);
			ZwClose(h);
		}
	}
	ExFreePool(dacl);
	return st;
}
