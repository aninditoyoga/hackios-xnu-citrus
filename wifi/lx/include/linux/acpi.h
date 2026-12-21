#ifndef _LX_LINUX_ACPI_H
#define _LX_LINUX_ACPI_H

#include <linux/types.h>
#include <linux/device.h>

typedef void *acpi_handle;
typedef uint32_t acpi_status;
typedef char *acpi_string;

#define ACPI_ALLOCATE_BUFFER	((size_t)-1)
#define ACPI_FAILURE(status)	((status) != 0)
#define ACPI_HANDLE(dev)	((acpi_handle)NULL)

#define ACPI_TYPE_INTEGER	0x01
#define ACPI_TYPE_PACKAGE	0x04

union acpi_object {
	uint32_t type;
	struct {
		uint32_t type;
		uint64_t value;
	} integer;
	struct {
		uint32_t type;
		uint32_t count;
		union acpi_object *elements;
	} package;
};

struct acpi_buffer {
	size_t length;
	void *pointer;
};

static inline acpi_status
acpi_get_handle(acpi_handle parent, acpi_string pathname, acpi_handle *ret_handle)
{
	return (1);
}

static inline acpi_status
acpi_evaluate_object(acpi_handle obj, acpi_string pathname, void *ext_params, struct acpi_buffer *ret)
{
	return (1);
}

#endif

