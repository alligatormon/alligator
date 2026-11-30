#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include "main.h"
int validate_domainname(char *domainname, size_t len)
{
	if ( len < 2 )
		return 0;
	if ( len > 255 )
		return 0;

	int64_t point = 0, i;
	for ( i=0; i<len; i++ )
	{
		if ( domainname[i] == '.' )
		{
			if (i-point > 63)
				return 0;
			point = i;
		}
		else if ( isdigit((unsigned char)domainname[i]) )
			{}
		else if ( domainname[i] == '-' )
			{}
		else if ( !isalpha((unsigned char)domainname[i]) )
			return 0;
	}
	if ( point == 0 )
		return 0;
	if ( len-2 <= point )
		return 0;
	return 1;
}

int validate_path(char *path, size_t len)
{
	if ( len > 1000 )
		return 0;
#ifndef _WIN64
	if ( path[0] != '/' )
		return 0;
#endif
#ifdef __MACH__
	if ( len != strcspn(path, ":") )
		return 0;
#endif
#ifdef _WIN64
	if ( path[1] != ':' || path[1] != '\\' )
		return 0;
	if ( len != strcspn(path, "/:*\"<>|") )
		return 0;
#endif
	return 1;
}

int prometheus_metric_name_normalizer(char *str, size_t sz)
{
	int64_t i;
	for (i=0; i<sz; i++)
		if (isalpha((unsigned char)str[i]) || str[i] == '_' || str[i] == ':')
			continue;
		else if (isdigit((unsigned char)str[i]))
			continue;
		else if (str[i] == 0)
			return 1;
		else
			str[i] = '_';

	return 1;
}

int prometheus_metric_name_valid(const char *str, size_t sz)
{
	size_t i;

	if (!str || !sz)
		return 0;
	if (!(isalpha((unsigned char)str[0]) || str[0] == '_' || str[0] == ':'))
		return 0;
	for (i = 1; i < sz; i++)
	{
		unsigned char c = (unsigned char)str[i];
		if (isalpha(c) || isdigit(c) || c == '_' || c == ':')
			continue;
		return 0;
	}
	return 1;
}

int metric_name_normalizer(char *str, size_t sz)
{
	int64_t i;
	for (i=0; i<sz; i++)
		if ( isalpha((unsigned char)str[i]) || str[i] == '_' )
			continue;
		else if (isdigit((unsigned char)str[i]))
			continue;
		else if (str[i] == 0)
			return 1;
		else
			str[i] = '_';

	return 1;
}

int metric_name_validator(char *str, size_t sz)
{
	int64_t i;
	if (isalpha((unsigned char)str[0]) || str[0] == '_' || str[0] == ':') {}
	else
		return 0;

	for (i=1; i<sz; i++)
		if (isalpha((unsigned char)str[i]) || str[i] == '_')
			continue;
		else if (isdigit((unsigned char)str[i]))
			continue;
		else
		{
			return 0;
		}

	return 1;
}

int metric_name_validator_promstatsd(char *str, size_t sz)
{
	int64_t i;
	if (isalpha((unsigned char)str[0]) || str[0] == '_' || str[0] == ':') {}
	else
		return 0;

	for (i=1; i<sz; i++)
		if (isalpha((unsigned char)str[i]) || str[i] == '_' || str[i] == '.' || str[i] == ',' || str[i] == ':' || str[i] == '-')
			continue;
		else if (isdigit((unsigned char)str[i]))
			continue;
		else
			return 0;

	return 1;
}

void tag_normalizer_statsd(char *str, size_t sz)
{
	uint64_t i;

	for (i=0; i<sz; i++)
		if (isalpha((unsigned char)str[i]) || str[i] == '_' || str[i] == '-')
			continue;
		else if (isdigit((unsigned char)str[i]))
			continue;
		else
			str[i] = '_';
}

void tag_normalizer_dynatrace(char *str, size_t sz)
{
	uint64_t i;

	for (i=0; i<sz; i++)
		if (isalpha((unsigned char)str[i]) || str[i] == '_' || str[i] == '.' || str[i] == '-')
			continue;
		else if (isdigit((unsigned char)str[i]))
			continue;
		else
			str[i] = '_';
}

void tag_normalizer_graphite(char *str, size_t sz)
{
	int64_t i;
	for (i=0; i<sz; i++)
		if (isalpha((unsigned char)str[i]) || str[i] == '_' || str[i] == '.' || str[i] == '-')
			continue;
		else if (isdigit((unsigned char)str[i]))
			continue;
		else if (str[i] == 0)
			break;
		else if (str[i] == ' ')
			str[i] = '_';
		else
			str[i] = '_';

	return;
}

void tag_normalizer_influxdb(char *str, size_t sz)
{
	uint64_t i;
	for (i=0; i<sz; i++)
		if (isalnum(str[i]) || str[i]=='_' || str[i]=='-' || str[i]=='.')
			continue;
		else
			str[i] = '_';

	return;
}

int metric_label_validator(char *str, size_t sz)
{
	int64_t i;
	for (i=0; i<sz; i++)
		if ( isalpha((unsigned char)str[i]) || str[i] == '_' || str[i] == ':' || str[i] == '.' || str[i] == '-')
			continue;
		else if (isdigit((unsigned char)str[i]))
			continue;
		else
			return 0;

	return 1;
}

void metric_label_value_validator_normalizer(char *str, size_t sz)
{
	size_t i;
	for (i=0; i<sz && str[i]; i++)
		if (str[i] == '\\')
			str[i] = '_';
		else if (str[i] == '"')
			str[i] = '_';
		else if (str[i] == '\'')
			str[i] = '_';
		else if (str[i] == '\t' || str[i] == '\r' || str[i] == '\n')
			str[i] = ' ';
		else
			continue;
}

int metric_value_validator(char *str, size_t sz)
{
	int64_t i = 0;
	int type = 0;
	if (str[i] == '-' && sz > 1)
	{
		++i;
		type = DATATYPE_INT;
	}

	for (; i<sz; i++)
	{
		if ( isdigit((unsigned char)str[i]) || str[i] == '.' )
		{
			if ( isdigit((unsigned char)str[i]) && type != DATATYPE_INT && type != DATATYPE_UINT && type != DATATYPE_DOUBLE)
				type = DATATYPE_INT;
			else if ( isdigit((unsigned char)str[i]) && type != DATATYPE_INT && type != DATATYPE_UINT && type != DATATYPE_DOUBLE)
				type = DATATYPE_INT;
			else if (str[i] == '.' && type != DATATYPE_DOUBLE)
				type = DATATYPE_DOUBLE;
			else if (str[i] == '.' && type == DATATYPE_DOUBLE)
				return 0;
			else if (type == DATATYPE_INT || type == DATATYPE_DOUBLE) {}
		}
		else
			return 0;
	}

	return type;
}
