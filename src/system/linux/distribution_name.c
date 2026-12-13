#include <stdio.h>
#include <string.h>
#include "main.h"
extern aconf *ac;

static int os_release_is_key(const char *buf, const char *key)
{
	size_t klen = strlen(key);
	return !strncmp(buf, key, klen) && buf[klen] == '=';
}

static void os_release_copy_value(char *dst, size_t dstsz, const char *buf, const char *key)
{
	const char *ptr = buf + strlen(key);
	ptr += strspn(ptr, "=\"");
	char tmp[255];
	strlcpy(tmp, ptr, sizeof(tmp));
	tmp[strcspn(tmp, "\r\n\"")] = 0;
	strlcpy(dst, tmp, dstsz);
}

void get_distribution_name()
{
	char fname[255];
	char buf[255];
	char name[255] = "";
	char version[255] = "";
	char version_id[255] = "";
	char build_id[255] = "";
	char pretty_name[255] = "";
	snprintf(fname, 254, "%s/os-release", ac->system_etcdir);
	FILE *fd = fopen(fname, "r");
	if (!fd)
		return;

	while (fgets(buf, 255, fd))
	{
		if (os_release_is_key(buf, "NAME"))
			os_release_copy_value(name, sizeof(name), buf, "NAME");
		else if (os_release_is_key(buf, "VERSION"))
			os_release_copy_value(version, sizeof(version), buf, "VERSION");
		else if (os_release_is_key(buf, "VERSION_ID"))
			os_release_copy_value(version_id, sizeof(version_id), buf, "VERSION_ID");
		else if (os_release_is_key(buf, "BUILD_ID"))
			os_release_copy_value(build_id, sizeof(build_id), buf, "BUILD_ID");
		else if (os_release_is_key(buf, "PRETTY_NAME"))
			os_release_copy_value(pretty_name, sizeof(pretty_name), buf, "PRETTY_NAME");
	}

	if (!version[0]) {
		if (version_id[0])
			strlcpy(version, version_id, sizeof(version));
		else if (build_id[0])
			strlcpy(version, build_id, sizeof(version));
	}
	if (!pretty_name[0] && name[0]) {
		if (version[0])
			snprintf(pretty_name, sizeof(pretty_name), "%s %s", name, version);
		else
			strlcpy(pretty_name, name, sizeof(pretty_name));
	}
	if (!name[0] && !pretty_name[0]) {
		fclose(fd);
		return;
	}

	uint64_t okval = 1;
	metric_add_labels4("os_distribution", &okval, DATATYPE_UINT, ac->system_carg, "os", "linux", "name", name, "version", version, "pretty", pretty_name);
	fclose(fd);
}
