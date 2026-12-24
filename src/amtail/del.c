#include "amtail/type.h"
#include "main.h"

extern aconf *ac;

int amtail_del(char *name)
{
	if (!ac || !ac->amtail || !name)
		return 0;

	return amtail_node_remove(name);
}
